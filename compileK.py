import pathlib, re
exts = {".c", ".h", ".s", ".S", ".asm", ".ld"}
skip_dirs = {"tests", "build", "bin", ".git"}
doxy_block = re.compile(r"/\*[*!][\s\S]*?\*/")
doxy_line = re.compile(r"^[ \t]*//[/!].*$", re.M)

with open("kernel_clean.txt", "w") as out:
    for p in sorted(pathlib.Path(".").rglob("*")):
        if any(part in skip_dirs for part in p.parts):
            continue
        if p.is_file() and (p.suffix in exts or p.name in {"Makefile", "CMakeLists.txt"}):
            if p.name == "VESA.h":
                continue
            txt = p.read_text(errors="ignore")
            txt = doxy_block.sub("", txt)
            txt = doxy_line.sub("", txt)
            txt = re.sub(r"\n{3,}", "\n\n", txt)
            out.write(f"\n=== FILE: {p} ===\n{txt}\n")