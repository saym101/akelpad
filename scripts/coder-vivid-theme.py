import re
import sys
from pathlib import Path

ini = Path(sys.argv[1])
text = ini.read_text(encoding="utf-16")
lines = text.splitlines()

def get_hex(name: str) -> str:
    prefix = "/" + name + "="
    for ln in lines:
        if ln.startswith(prefix):
            return ln[len(prefix):]
    raise SystemExit(f"theme {name!r} not found")

hexval = get_hex("Default & SChars")
orig = bytes.fromhex(hexval).decode("utf-16-le")
print("orig len", len(orig), "tail", repr(orig[-6:]))

colors = {
    "STR": "#C2410C",
    "COMM": "#0B7A3B",
    "VAR": "#0B7285",
    "DEL1": "#C81E1E",
    "DEL2": "#C81E1E",
    "TYPE": "#0550AE",
    "OP": "#0550AE",
    "TAG": "#116329",
    "ATTR": "#8250DF",
    "IF": "#0550AE",
    "AREA": "#9A3412",
    "NUM": "#9A3412",
    "XCMD": "#116329",
    "XNUM": "#0550AE",
    "XSTR": "#9A3412",
    "HighLight_BasicTextColor": "#1F2328",
    "HighLight_BasicBkColor": "#FFFFFF",
    "HighLight_UrlColor": "#0969DA",
    "HighLight_ActiveUrlColor": "#0550AE",
    "HighLight_VisitUrlColor": "#8250DF",
}
theme = orig
for key, val in colors.items():
    pattern = re.compile(r"(^|\r)" + re.escape(key) + r' "[^"]*"')
    theme, n = pattern.subn(lambda m, k=key, v=val: m.group(1) + k + ' "' + v + '"', theme)
    if n != 1:
        print("WARN", key, "replacements", n)
print("changed", theme != orig)
new_hex = theme.encode("utf-16-le").hex().upper()

out = []
for ln in lines:
    if ln.startswith("/One Dark Pro="):
        out.append(ln)
        out.append("/Fork Light=" + new_hex)
        continue
    if ln.startswith("VarThemeList="):
        if "Fork Light" not in ln:
            ln = ln + "|Fork Light"
        out.append(ln)
        continue
    if ln.startswith("VarThemeActive="):
        out.append("VarThemeActive=Fork Light")
        continue
    out.append(ln)

ini.write_text("\r\n".join(out), encoding="utf-16")
print("written", ini)
