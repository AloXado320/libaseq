#!/usr/bin/env python3
"""
Assemble a disassembled sequence (.s) into a raw .m64 blob in pure Python.

This is the counterpart to seq_decoder.py and no longer needs a C toolchain.
It implements the small C-preprocessor subset and GNU-as subset used by the
sequence sources: #include/#if/#ifdef/#ifndef/#else/#endif, .macro/.endm,
.if/.else/.endif, .set, .section, .align and .byte.

Examples:
    python3 tools/seq_encoder.py sound/sequences/00_sound_player.s 00.m64
    python3 tools/seq_encoder.py --version eu custom.s custom.m64
    python3 tools/seq_encoder.py -D VERSION_SH=1 custom.s custom.m64
"""

import argparse
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

VERSION_DEFINES = {
    "jp": "VERSION_JP=1",
    "us": "VERSION_US=1",
    "eu": "VERSION_EU=1",
    "sh": "VERSION_SH=1",
    "cn": "VERSION_CN=1",
}


class SeqEncodeError(RuntimeError):
    pass


class SourceLine:
    __slots__ = ("text", "path", "lineno")

    def __init__(self, text, path, lineno):
        self.text = text
        self.path = path
        self.lineno = lineno


class Macro:
    __slots__ = ("name", "params", "body")

    def __init__(self, name, params, body):
        self.name = name
        self.params = params  # list of (name, default-or-None)
        self.body = body


class Statement:
    __slots__ = ("kind", "line", "name", "exprs", "align", "fill")

    def __init__(self, kind, line, name="", exprs=None, align=1, fill=0):
        self.kind = kind
        self.line = line
        self.name = name
        self.exprs = exprs or []
        self.align = align
        self.fill = fill


def _strip_comments(text):
    """Remove C/C++ comments while preserving line numbers."""
    out = []
    i = 0
    n = len(text)
    in_block = False
    in_line = False
    in_string = False

    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""

        if in_block:
            if ch == "*" and nxt == "/":
                out.append("  ")
                i += 2
                in_block = False
            elif ch == "\n":
                out.append("\n")
                i += 1
            else:
                out.append(" ")
                i += 1
        elif in_line:
            if ch == "\n":
                out.append("\n")
                in_line = False
            else:
                out.append(" ")
            i += 1
        elif in_string:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
            else:
                if ch == '"':
                    in_string = False
                i += 1
        else:
            if ch == "/" and nxt == "*":
                out.append("  ")
                i += 2
                in_block = True
            elif ch == "/" and nxt == "/":
                out.append("  ")
                i += 2
                in_line = True
            elif ch == '"':
                out.append(ch)
                in_string = True
                i += 1
            else:
                out.append(ch)
                i += 1

    return "".join(out)


def _eval_pp_expr(expr, defines):
    def replace_defined(match):
        name = match.group(1) or match.group(2)
        return "1" if name in defines else "0"

    expr = re.sub(r"\bdefined\s*\(\s*([A-Za-z_]\w*)\s*\)",
                  replace_defined, expr)
    expr = re.sub(r"\bdefined\s+([A-Za-z_]\w*)", replace_defined, expr)

    def replace_ident(match):
        name = match.group(0)
        if name in ("and", "or", "not"):
            return name
        return str(defines.get(name, 0))

    expr = re.sub(r"\b[A-Za-z_]\w*\b", replace_ident, expr)
    expr = expr.replace("&&", " and ").replace("||", " or ")
    expr = re.sub(r"!(?!=)", " not ", expr)

    try:
        return bool(eval(expr, {"__builtins__": {}}, {}))
    except Exception as exc:
        raise SeqEncodeError(
            "bad preprocessor expression '{}': {}".format(expr, exc))


def _resolve_include(name, current_file, include_dirs):
    candidate = Path(name)
    candidates = []
    if candidate.is_absolute():
        candidates.append(candidate)
    else:
        candidates.append(Path(current_file).parent / candidate)
        candidates.extend(d / candidate for d in include_dirs)
    for path in candidates:
        if path.is_file():
            return path
    raise SeqEncodeError(
        "could not find include '{}' (included from {})".format(
            name, current_file))


def _preprocess_file(path, defines, include_dirs, out_lines, include_stack):
    path = Path(path)
    key = path.resolve()
    if key in include_stack:
        raise SeqEncodeError("recursive include of {}".format(path))
    include_stack.append(key)

    try:
        text = path.read_text(encoding="utf-8", errors="replace")
        text = _strip_comments(text)
        cond_stack = []

        def active():
            return cond_stack[-1][1] if cond_stack else True

        for lineno, raw in enumerate(text.splitlines(), 1):
            stripped = raw.strip()
            if not stripped.startswith("#"):
                if active():
                    out_lines.append(SourceLine(raw, path, lineno))
                continue

            directive = stripped[1:].strip()
            if not directive:
                continue
            match = re.match(r"([A-Za-z_]\w*)\s*(.*)$", directive)
            if not match:
                if active():
                    raise SeqEncodeError(
                        "{}:{}: bad preprocessor directive".format(path, lineno))
                continue
            name = match.group(1)
            rest = match.group(2).strip()

            if name == "include":
                if active():
                    inc_match = re.match(r'["<]([^">]+)[">]', rest)
                    if not inc_match:
                        raise SeqEncodeError(
                            "{}:{}: malformed #include".format(path, lineno))
                    inc_path = _resolve_include(
                        inc_match.group(1), path, include_dirs)
                    _preprocess_file(inc_path, defines, include_dirs,
                                     out_lines, include_stack)
            elif name in ("if", "ifdef", "ifndef"):
                parent = active()
                if name == "if":
                    cond = _eval_pp_expr(rest, defines) if parent else False
                else:
                    sym = rest.split()[0] if rest else ""
                    if not sym:
                        raise SeqEncodeError(
                            "{}:{}: #{} needs a name".format(path, lineno, name))
                    cond = (sym in defines) if name == "ifdef" else (
                        sym not in defines)
                cond_stack.append([parent, parent and cond, parent and cond])
            elif name == "elif":
                if not cond_stack:
                    raise SeqEncodeError(
                        "{}:{}: #elif without #if".format(path, lineno))
                entry = cond_stack[-1]
                if entry[0] and not entry[2]:
                    cond = _eval_pp_expr(rest, defines)
                    entry[1] = cond
                    if cond:
                        entry[2] = True
                else:
                    entry[1] = False
            elif name == "else":
                if not cond_stack:
                    raise SeqEncodeError(
                        "{}:{}: #else without #if".format(path, lineno))
                entry = cond_stack[-1]
                if entry[0] and not entry[2]:
                    entry[1] = True
                    entry[2] = True
                else:
                    entry[1] = False
            elif name == "endif":
                if not cond_stack:
                    raise SeqEncodeError(
                        "{}:{}: #endif without #if".format(path, lineno))
                cond_stack.pop()
            elif name == "define":
                if active():
                    def_match = re.match(
                        r"([A-Za-z_]\w*)(?:\s+(.*))?$", rest)
                    if not def_match:
                        raise SeqEncodeError(
                            "{}:{}: malformed #define".format(path, lineno))
                    sym = def_match.group(1)
                    value = def_match.group(2)
                    if value is None:
                        defines[sym] = 1
                    else:
                        try:
                            defines[sym] = int(value, 0)
                        except ValueError:
                            defines[sym] = 1
            elif name == "undef":
                if active() and rest:
                    defines.pop(rest.split()[0], None)
            elif name == "pragma":
                pass
            elif name == "error":
                if active():
                    raise SeqEncodeError(
                        "{}:{}: #error {}".format(path, lineno, rest))
            else:
                if active():
                    raise SeqEncodeError(
                        "{}:{}: unsupported preprocessor directive #{}".format(
                            path, lineno, name))

        if cond_stack:
            raise SeqEncodeError(
                "{}: unterminated #if/#ifdef".format(path))
    finally:
        include_stack.pop()


def _parse_directive(text):
    stripped = text.strip()
    if not stripped.startswith("."):
        return None
    match = re.match(r"^\.([A-Za-z_][A-Za-z0-9_]*)(.*)$", stripped)
    if not match:
        return None
    name = match.group(1)
    rest = match.group(2)
    if rest.lstrip().startswith(":"):
        return None
    return name, rest.strip()


def _split_top_level_commas(text):
    parts = []
    buf = []
    depth = 0
    for ch in text:
        if ch == "(":
            depth += 1
            buf.append(ch)
        elif ch == ")":
            depth -= 1
            buf.append(ch)
        elif ch == "," and depth == 0:
            parts.append("".join(buf).strip())
            buf = []
        else:
            buf.append(ch)
    parts.append("".join(buf).strip())
    return [part for part in parts if part]


def _split_macro_args(text, line):
    args = []
    buf = []
    depth = 0
    for ch in text:
        if ch == "(":
            depth += 1
            buf.append(ch)
        elif ch == ")":
            depth -= 1
            if depth < 0:
                raise SeqEncodeError(
                    "{}:{}: unmatched ')' in macro arguments".format(
                        line.path, line.lineno))
            buf.append(ch)
        elif depth == 0 and (ch == "," or ch.isspace()):
            if buf:
                arg = "".join(buf).strip()
                if arg:
                    args.append(arg)
                buf = []
        else:
            buf.append(ch)
    if buf:
        arg = "".join(buf).strip()
        if arg:
            args.append(arg)
    if depth != 0:
        raise SeqEncodeError(
            "{}:{}: unmatched '(' in macro arguments".format(
                line.path, line.lineno))
    return args


def _eval_expr(expr, symbols, line):
    expr = expr.strip()
    if not expr:
        raise SeqEncodeError(
            "{}:{}: empty expression".format(line.path, line.lineno))

    def replace_symbol(match):
        name = match.group(1)
        if name in symbols:
            return str(symbols[name])
        raise SeqEncodeError(
            "{}:{}: undefined symbol '{}' in '{}'".format(
                line.path, line.lineno, name, expr))

    py_expr = re.sub(
        r"(?<![0-9A-Za-z_.$])([A-Za-z_.$][A-Za-z0-9_.$]*)",
        replace_symbol, expr)
    py_expr = py_expr.replace("&&", " and ").replace("||", " or ")
    py_expr = re.sub(r"!(?!=)", " not ", py_expr)

    try:
        value = eval(py_expr, {"__builtins__": {}}, {})
    except Exception as exc:
        raise SeqEncodeError(
            "{}:{}: cannot evaluate '{}': {}".format(
                line.path, line.lineno, expr, exc))

    if isinstance(value, bool):
        return int(value)
    if not isinstance(value, int):
        raise SeqEncodeError(
            "{}:{}: expression '{}' did not evaluate to an integer".format(
                line.path, line.lineno, expr))
    return value


def _align_up(value, alignment):
    if alignment <= 1:
        return value
    return (value + alignment - 1) & ~(alignment - 1)


class Assembler:
    def __init__(self):
        self.constants = {}
        self.macros = {}
        self.statements = []
        self.in_rodata = False
        self.macro_counter = 0

    def error(self, line, message):
        raise SeqEncodeError(
            "{}:{}: {}".format(line.path, line.lineno, message))

    def build(self, lines):
        self.process_lines(lines)
        return self.generate()

    def process_lines(self, lines):
        i = 0
        while i < len(lines):
            line = lines[i]
            text = line.text.strip()
            if not text:
                i += 1
                continue

            while True:
                label_match = re.match(
                    r"^([A-Za-z_.$][A-Za-z0-9_.$]*)\s*:\s*(.*)$", text)
                if not label_match:
                    break
                label = label_match.group(1)
                if self.in_rodata:
                    self.statements.append(
                        Statement("label", line, name=label))
                text = label_match.group(2).strip()
                if not text:
                    break
            if not text:
                i += 1
                continue

            directive = _parse_directive(text)
            if directive is not None:
                name, rest = directive

                if name == "macro":
                    end_idx = self.find_macro_end(lines, i, line)
                    self.define_macro(rest, lines[i + 1:end_idx], line)
                    i = end_idx + 1
                    continue
                if name == "endm":
                    self.error(line, "unexpected .endm")
                if name in ("if", "ifdef", "ifndef"):
                    else_idx, endif_idx = self.find_conditional(lines, i, line)
                    cond = self.eval_condition(name, rest, line)
                    if else_idx is not None:
                        branch = (lines[i + 1:else_idx] if cond
                                  else lines[else_idx + 1:endif_idx])
                    else:
                        branch = lines[i + 1:endif_idx] if cond else []
                    self.process_lines(branch)
                    i = endif_idx + 1
                    continue
                if name in ("else", "elif", "endif"):
                    self.error(line, "unexpected ." + name)
                if name == "set":
                    self.handle_set(rest, line)
                    i += 1
                    continue
                if name == "byte":
                    exprs = _split_top_level_commas(rest)
                    if not exprs:
                        self.error(line, ".byte needs at least one value")
                    if self.in_rodata:
                        self.statements.append(
                            Statement("bytes", line, exprs=exprs))
                    i += 1
                    continue
                if name == "align":
                    args = _split_top_level_commas(rest)
                    if not args:
                        self.error(line, ".align needs an alignment")
                    power = _eval_expr(args[0], self.constants, line)
                    fill = (_eval_expr(args[1], self.constants, line)
                            if len(args) > 1 else 0)
                    if power < 0 or power > 30:
                        self.error(line, ".align power out of range")
                    if self.in_rodata:
                        self.statements.append(Statement(
                            "align", line, align=1 << power,
                            fill=fill & 0xff))
                    i += 1
                    continue
                if name == "section":
                    section = (rest.split(None, 1)[0].split(",")[0]
                               .strip().strip('"')) if rest else ""
                    self.in_rodata = (section == ".rodata")
                    i += 1
                    continue
                if name in ("text", "data", "bss"):
                    self.in_rodata = False
                    i += 1
                    continue
                self.error(line, "unsupported directive ." + name)

            parts = text.split(None, 1)
            macro_name = parts[0]
            arg_text = parts[1] if len(parts) > 1 else ""
            macro = self.macros.get(macro_name)
            if macro is None:
                self.error(
                    line, "unknown instruction or macro '{}'".format(
                        macro_name))
            args = _split_macro_args(arg_text, line)
            bindings = self.bind_macro(macro, args, line)
            self.macro_counter += 1
            unique = "__seqenc_macro_{}".format(self.macro_counter)
            expanded = []
            for body_line in macro.body:
                new_text = self.substitute(
                    body_line.text, bindings, unique, line)
                expanded.append(SourceLine(new_text, line.path, line.lineno))
            self.process_lines(expanded)
            i += 1

    def find_macro_end(self, lines, start, call_line):
        for j in range(start + 1, len(lines)):
            directive = _parse_directive(lines[j].text)
            if directive is not None and directive[0] == "endm":
                return j
        self.error(call_line, ".macro without matching .endm")

    def define_macro(self, rest, body, line):
        parts = rest.split(None, 1)
        if not parts:
            self.error(line, ".macro needs a name")
        name = parts[0]
        if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", name):
            self.error(line, "invalid macro name '{}'".format(name))
        if name in self.macros:
            self.error(line, "macro '{}' is already defined".format(name))
        param_text = parts[1] if len(parts) > 1 else ""
        param_tokens = (_split_macro_args(param_text, line)
                        if param_text.strip() else [])
        params = []
        for token in param_tokens:
            if "=" in token:
                pname, default = token.split("=", 1)
                pname = pname.strip()
                default = default.strip()
            else:
                pname = token.strip()
                default = None
            if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", pname):
                self.error(line, "invalid macro parameter '{}'".format(pname))
            params.append((pname, default))
        self.macros[name] = Macro(name, params, body)

    def find_conditional(self, lines, start, call_line):
        depth = 0
        else_idx = None
        for j in range(start + 1, len(lines)):
            directive = _parse_directive(lines[j].text)
            if directive is None:
                continue
            name = directive[0]
            if name in ("if", "ifdef", "ifndef"):
                depth += 1
            elif name == "endif":
                if depth == 0:
                    return else_idx, j
                depth -= 1
            elif name == "else" and depth == 0:
                if else_idx is not None:
                    self.error(lines[j], "duplicate .else")
                else_idx = j
        self.error(call_line, ".if without matching .endif")

    def eval_condition(self, name, rest, line):
        if name == "if":
            return _eval_expr(rest, self.constants, line) != 0
        sym = rest.split()[0] if rest else ""
        if not sym:
            self.error(line, ".{} needs a symbol".format(name))
        if name == "ifdef":
            return sym in self.constants
        return sym not in self.constants

    def handle_set(self, rest, line):
        match = re.match(
            r"^([A-Za-z_.$][A-Za-z0-9_.$]*)\s*,?\s*(.+)$", rest)
        if not match:
            self.error(line, "malformed .set")
        name = match.group(1)
        value = _eval_expr(match.group(2).strip(), self.constants, line)
        self.constants[name] = value

    def bind_macro(self, macro, args, line):
        if len(args) > len(macro.params):
            self.error(
                line, "macro '{}' takes at most {} argument(s)".format(
                    macro.name, len(macro.params)))
        bindings = {}
        for idx, (pname, default) in enumerate(macro.params):
            if idx < len(args):
                bindings[pname] = args[idx]
            elif default is not None:
                bindings[pname] = default
            else:
                self.error(
                    line, "macro '{}' is missing argument '{}'".format(
                        macro.name, pname))
        return bindings

    def substitute(self, text, bindings, unique, call_line):
        text = text.replace("\\@", unique)

        def replace_param(match):
            key = match.group(1)
            if key in bindings:
                return bindings[key]
            self.error(
                call_line, "macro parameter '\\{}' is not defined".format(key))

        return re.sub(r"\\([A-Za-z_][A-Za-z0-9_]*)", replace_param, text)

    def generate(self):
        labels = {}
        offset = 0
        for st in self.statements:
            if st.kind == "label":
                if st.name in labels:
                    self.error(st.line, "duplicate label '{}'".format(st.name))
                labels[st.name] = offset
            elif st.kind == "bytes":
                offset += len(st.exprs)
            elif st.kind == "align":
                offset = _align_up(offset, st.align)

        symbols = dict(self.constants)
        symbols.update(labels)

        out = bytearray()
        offset = 0
        for st in self.statements:
            if st.kind == "bytes":
                for expr in st.exprs:
                    value = _eval_expr(expr, symbols, st.line)
                    out.append(value & 0xff)
                    offset += 1
            elif st.kind == "align":
                target = _align_up(offset, st.align)
                if target > offset:
                    out.extend(bytes([st.fill & 0xff]) * (target - offset))
                    offset = target
        return bytes(out)


def _split_define_args(argv):
    """Support both '-D NAME=1' and '-DNAME=1'."""
    defines = []
    rest = []
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg == "-D":
            if i + 1 >= len(argv):
                raise SystemExit("-D needs an argument")
            defines.append(argv[i + 1])
            i += 2
        elif arg.startswith("-D") and len(arg) > 2:
            defines.append(arg[2:])
            i += 1
        else:
            rest.append(arg)
            i += 1
    return defines, rest


def _build_defines(defines, version):
    result = {}
    for item in list(defines or []):
        if "=" in item:
            name, value = item.split("=", 1)
            name = name.strip()
            value = value.strip()
        else:
            name = item.strip()
            value = "1"
        if not name:
            raise ValueError("empty define name")
        try:
            result[name] = int(value, 0) if value else 1
        except ValueError:
            result[name] = 1

    if not any(name.startswith("VERSION_") for name in result):
        version_define = VERSION_DEFINES.get(version)
        if version_define is None:
            raise ValueError("unknown version '{}'".format(version))
        name, value = version_define.split("=", 1)
        result[name] = int(value, 0)
    result.setdefault("_LANGUAGE_ASSEMBLY", 1)
    return result


def encode(input_s, output_m64, version="us", defines=None, include_dirs=None):
    input_s = Path(input_s)
    output_m64 = Path(output_m64)
    if not input_s.is_file():
        raise FileNotFoundError(str(input_s))

    define_map = _build_defines(defines, version)
    includes = [REPO_ROOT / "include", REPO_ROOT]
    includes.extend(Path(path) for path in (include_dirs or []))

    lines = []
    _preprocess_file(input_s, define_map, includes, lines, [])
    data = Assembler().build(lines)

    output_m64.parent.mkdir(parents=True, exist_ok=True)
    output_m64.write_bytes(data)
    return output_m64


def main(argv=None):
    raw_argv = list(sys.argv[1:] if argv is None else argv)
    manual_defines, raw_argv = _split_define_args(raw_argv)

    parser = argparse.ArgumentParser(
        description="Assemble a sequence .s file into a raw .m64 blob."
    )
    parser.add_argument("input_s", help="input .s file")
    parser.add_argument("output_m64", help="output .m64 file")
    parser.add_argument("--version", default="us",
                        choices=sorted(VERSION_DEFINES),
                        help="version defines (default: us)")
    parser.add_argument("-D", dest="defines", action="append", default=[],
                        help="additional preprocessor define")
    parser.add_argument("-I", dest="include_dirs", action="append", default=[],
                        help="additional include directory")
    args = parser.parse_args(raw_argv)

    defines = manual_defines + args.defines

    try:
        output = encode(
            args.input_s,
            args.output_m64,
            version=args.version,
            defines=defines,
            include_dirs=args.include_dirs,
        )
    except Exception as exc:
        print("seq_encoder: {}".format(exc), file=sys.stderr)
        return 1

    print(output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
