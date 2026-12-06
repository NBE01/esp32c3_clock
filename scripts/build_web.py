from pathlib import Path

Import("env")
project = Path(env.subst("$PROJECT_DIR"))
page = (project / "web" / "index.html").read_text(encoding="utf-8-sig")
generated = project / ".pio" / "generated"
generated.mkdir(parents=True, exist_ok=True)
header = generated / "web_page.inc"
content = 'R"ESP_CLOCK_PAGE(' + page + ')ESP_CLOCK_PAGE"\n'
if ')ESP_CLOCK_PAGE"' in page:
    raise ValueError("Web page contains the C++ raw string delimiter")
if not header.exists() or header.read_text(encoding="utf-8") != content:
    header.write_text(content, encoding="utf-8")
