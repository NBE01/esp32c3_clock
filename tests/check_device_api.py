"""Run against a clock already in CONFIG_MODE. Optional writes use a test unit."""
import argparse
import http.client
import json
import time


HOST = "192.168.4.1"
ORIGIN = f"http://{HOST}"


def exchange(path, method="GET", body=None, token=None, origin=ORIGIN, host=HOST):
    headers = {"Host": host, "Connection": "close"}
    if body is not None:
        headers["Content-Type"] = "application/json"
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
    if token is not None:
        headers.update({"Origin": origin, "X-CSRF-Token": token})
    connection = http.client.HTTPConnection(HOST, timeout=3)
    try:
        connection.request(method, path, body, headers)
        response = connection.getresponse()
        raw = response.read()
        payload = json.loads(raw) if response.getheader("Content-Type") == "application/json" else raw
        return response.status, payload, response.getheader("Location")
    finally:
        connection.close()


def expect(code, *args, **kwargs):
    status, payload, _ = exchange(*args, **kwargs)
    if status != code:
        raise AssertionError(f"{args[0]}: expected HTTP {code}, received {status}")
    return payload


def expect_off():
    try:
        status, _, _ = exchange("/api/status")
    except (OSError, http.client.HTTPException):
        return
    raise AssertionError(f"expected HTTP server to stop, received HTTP {status}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--save-led", action="store_true", help="change and restore LED brightness")
    parser.add_argument("--save-rgb", action="store_true", help="change and restore RGB settings")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--exit", action="store_true", help="end CONFIG_MODE and verify HTTP shutdown")
    modes.add_argument("--timeout", action="store_true", help="poll without writes until CONFIG_MODE expires")
    modes.add_argument("--reset", action="store_true", help="erase settings and history on a test unit")
    args = parser.parse_args()

    expect(200, "/")
    status, _, location = exchange("/generate_204", host="connectivitycheck.example")
    assert (status, location) == (302, ORIGIN + "/")
    s = expect(200, "/api/status")
    assert s["wifiState"] == "CONFIG_MODE"
    assert "rgbOn" in s
    config = expect(200, "/api/config")
    token = config["csrfToken"]
    assert "password" not in config["wifi"] and "hasPassword" in config["wifi"]
    assert set(config["rgb"]) == {
        "enabled", "red", "green", "blue", "brightness", "pattern", "preEnabled", "preMinutes"
    }
    expect(404, "/api/missing")
    expect(404, "/api/config/reset")
    expect(403, "/api/led", "PUT", config["led"], token, origin="http://foreign.example")
    expect(403, "/api/led", "PUT", config["led"])
    expect(400, "/api/led", "PUT", b'{"brightness":}', token)
    expect(413, "/api/led", "PUT", b" " * 1025, token)
    expect(400, "/api/led", "PUT", {**config["led"], "brightness": 101}, token)
    rgb = config["rgb"]
    expect(400, "/api/rgb", "PUT", {**rgb, "red": 256}, token)
    expect(400, "/api/rgb", "PUT", {**rgb, "brightness": 101}, token)
    expect(400, "/api/rgb", "PUT", {**rgb, "pattern": 3}, token)
    expect(400, "/api/rgb", "PUT", {**rgb, "preMinutes": 3}, token)
    expect(400, "/api/rgb", "PUT", {k: v for k, v in rgb.items() if k != "blue"}, token)
    expect(400, "/api/rgb", "PUT", {**rgb, "extra": 1}, token)
    expect(400, "/api/alarm", "PUT", {**config["alarm"], "weekly": True, "days": 0}, token)
    expect(400, "/api/time", "PUT", {"epoch": 0}, token)
    assert expect(200, "/api/config") == config
    print("PASS routing, rejected requests, unchanged configuration and password redaction")

    if args.save_led:
        old = config["led"]
        new = {**old, "brightness": (old["brightness"] + 1) % 101}
        expect(200, "/api/led", "PUT", new, token)
        try:
            assert expect(200, "/api/config")["led"] == new
        finally:
            expect(200, "/api/led", "PUT", old, token)
        assert expect(200, "/api/config")["led"] == old
        print("PASS LED save, readback and restoration")
    if args.save_rgb:
        old = config["rgb"]
        new = {**old, "brightness": (old["brightness"] + 1) % 101}
        expect(200, "/api/rgb", "PUT", new, token)
        try:
            assert expect(200, "/api/config")["rgb"] == new
        finally:
            expect(200, "/api/rgb", "PUT", old, token)
        assert expect(200, "/api/config")["rgb"] == old
        print("PASS RGB save, readback and restoration")
    if args.reset:
        expect(200, "/api/config/reset", "POST", {}, token)
        defaults = expect(200, "/api/config")
        assert not defaults["alarm"]["enabled"] and defaults["alarm"]["hour"] == 7
        assert not defaults["wifi"]["ssid"] and not defaults["wifi"]["hasPassword"]
        assert defaults["led"]["brightness"] == 70 and not defaults["led"]["preEnabled"]
        assert not defaults["rgb"]["enabled"] and defaults["rgb"]["brightness"] == 100
        print("PASS reset to defaults")
    if args.exit:
        expect(200, "/api/config/exit", "POST", {}, token)
        time.sleep(1)
        expect_off()
        print("PASS exit and HTTP shutdown")
    if args.timeout:
        deadline = time.monotonic() + expect(200, "/api/status")["configSeconds"] + 6
        while time.monotonic() < deadline:
            try:
                expect(200, "/api/status")
            except (OSError, http.client.HTTPException):
                if time.monotonic() + 10 < deadline:
                    raise AssertionError("mode ended too early") from None
                break
            time.sleep(3)
        else:
            raise AssertionError("polling kept configuration mode active")
        print("PASS polling did not prolong configuration mode")


if __name__ == "__main__":
    main()
