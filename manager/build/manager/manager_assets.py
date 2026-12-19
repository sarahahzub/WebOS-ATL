"""Resources shipped beside nrmgr.py. Each Android app gets a standalone launcher."""
import os


def read(name):
    path = os.path.join(os.path.dirname(__file__), "assets", name)
    with open(path, encoding="utf-8") as asset:
        return asset.read()


def render(name, **includes):
    text = read(name)
    for key, filename in includes.items():
        marker = f"@{key}@"
        if text.count(marker) != 1:
            raise ValueError(f"{name} must contain a single {marker}")
        if marker + "\n" in text:
            marker += "\n"
        text = text.replace(marker, read(filename))
    return text


RUN_SH = render("launcher.sh", PRIVATE_STATE="private-state.sh", LOG_TRIM="log-trim.sh")
PAGE = render("index.html", SCRIPT="manager.js")
LOGIN = read("login.html")
CSS = read("manager.css")
