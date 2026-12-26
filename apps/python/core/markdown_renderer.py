"""纯 Qt 6 轻量 Markdown + LaTeX 数学公式渲染器（与 C++ 版 MarkdownRenderer 保持行为对齐）。"""

from __future__ import annotations

import html
import re

from PySide6.QtGui import QTextDocument

_DEFAULT_CSS_FONT_STACK = '"Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans CJK SC", "Source Han Sans SC", sans-serif'

_MATH_FONT_STACK = (
    "'KaTeX_Main', 'KaTeX_Math', 'KaTeX_AMS', 'Cambria Math', 'STIX Two Math', 'Latin Modern Math', "
    "'DejaVu Math TeX Gyre', 'Times New Roman', 'Microsoft YaHei UI', 'Microsoft YaHei', "
    "'Noto Sans CJK SC', 'Source Han Sans SC', serif"
)

_MATH_VAR_FONT_STACK = (
    "'KaTeX_Math', 'KaTeX_Main', 'Cambria Math', 'STIX Two Math', 'Latin Modern Math', "
    "'DejaVu Math TeX Gyre', 'Times New Roman', 'Microsoft YaHei UI', 'Microsoft YaHei', "
    "'Noto Sans CJK SC', 'Source Han Sans SC', serif"
)

_CODE_FONT_STACK = (
    "'Consolas', 'Cascadia Mono', 'JetBrains Mono', 'DejaVu Sans Mono', "
    "'Microsoft YaHei UI', 'Microsoft YaHei', 'Noto Sans CJK SC', 'Source Han Sans SC', monospace"
)

_LATEX_SYMBOLS: dict[str, str] = {
    "alpha": "α", "beta": "β", "gamma": "γ", "delta": "δ",
    "epsilon": "ϵ", "varepsilon": "ε", "zeta": "ζ", "eta": "η",
    "theta": "θ", "vartheta": "ϑ", "iota": "ι", "kappa": "κ",
    "lambda": "λ", "mu": "μ", "nu": "ν", "xi": "ξ",
    "pi": "π", "varpi": "ϖ", "rho": "ρ", "varrho": "ϱ",
    "sigma": "σ", "varsigma": "ς", "tau": "τ", "upsilon": "υ",
    "phi": "ϕ", "varphi": "φ", "chi": "χ", "psi": "ψ", "omega": "ω",
    "Gamma": "Γ", "Delta": "Δ", "Theta": "Θ", "Lambda": "Λ",
    "Xi": "Ξ", "Pi": "Π", "Sigma": "Σ", "Upsilon": "Υ",
    "Phi": "Φ", "Psi": "Ψ", "Omega": "Ω",
    "times": "×", "cdot": "⋅", "cdots": "⋯", "ldots": "…", "dots": "…",
    "vdots": "⋮", "ddots": "⋱", "pm": "±", "mp": "∓", "div": "÷",
    "ast": "∗", "star": "⋆", "circ": "∘", "bullet": "•", "oplus": "⊕", "otimes": "⊗",
    "le": "≤", "leq": "≤", "leqslant": "≤", "ge": "≥", "geq": "≥", "geqslant": "≥",
    "ne": "≠", "neq": "≠", "approx": "≈", "equiv": "≡", "sim": "∼", "simeq": "≃",
    "cong": "≅", "propto": "∝", "ll": "≪", "gg": "≫", "prec": "≺", "succ": "≻",
    "preceq": "⪯", "succeq": "⪰", "perp": "⊥", "parallel": "∥",
    "in": "∈", "notin": "∉", "ni": "∋", "subset": "⊂", "subseteq": "⊆",
    "supset": "⊃", "supseteq": "⊇", "cup": "∪", "cap": "∩", "bigcup": "⋃", "bigcap": "⋂",
    "setminus": "∖", "emptyset": "∅", "varnothing": "∅",
    "forall": "∀", "exists": "∃", "nexists": "∄", "neg": "¬", "lnot": "¬",
    "land": "∧", "wedge": "∧", "lor": "∨", "vee": "∨", "top": "⊤", "bot": "⊥",
    "therefore": "∴", "because": "∵",
    "to": "→", "rightarrow": "→", "longrightarrow": "⟶",
    "leftarrow": "←", "longleftarrow": "⟵", "leftrightarrow": "↔",
    "Rightarrow": "⇒", "implies": "⇒", "Leftarrow": "⇐",
    "Leftrightarrow": "⇔", "iff": "⇔", "mapsto": "↦", "uparrow": "↑", "downarrow": "↓",
    "sum": "∑", "prod": "∏", "coprod": "∐", "int": "∫", "iint": "∬", "iiint": "∭", "oint": "∮",
    "partial": "∂", "nabla": "∇", "infty": "∞", "ell": "ℓ", "hbar": "ℏ",
    "aleph": "ℵ", "Re": "ℜ", "Im": "ℑ", "wp": "℘", "angle": "∠", "triangle": "△",
    "langle": "⟨", "rangle": "⟩", "lfloor": "⌊", "rfloor": "⌋", "lceil": "⌈", "rceil": "⌉",
    "Vert": "‖", "|": "‖", "{": "{", "}": "}", "%": "%", "_": "_", "&": "&", "#": "#", "$": "$",
    "quad": "\u2003", "qquad": "\u2003\u2003", ",": "\u2009", ";": "\u2005", ":": "\u2005", " ": " ", "!": "",
    "sin": "sin", "cos": "cos", "tan": "tan", "cot": "cot", "sec": "sec", "csc": "csc",
    "arcsin": "arcsin", "arccos": "arccos", "arctan": "arctan",
    "sinh": "sinh", "cosh": "cosh", "tanh": "tanh",
    "exp": "exp", "log": "log", "ln": "ln", "lg": "lg",
    "lim": "lim", "limsup": "lim sup", "liminf": "lim inf",
    "sup": "sup", "inf": "inf", "max": "max", "min": "min",
    "argmax": "arg max", "argmin": "arg min", "arg": "arg",
    "det": "det", "dim": "dim", "deg": "deg", "gcd": "gcd", "hom": "hom",
    "ker": "ker", "Pr": "Pr", "tr": "tr", "rank": "rank", "diag": "diag",
    "softmax": "softmax", "sigmoid": "sigmoid", "ReLU": "ReLU",
}

_BB_MAP = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "𝔸𝔹ℂ𝔻𝔼𝔽𝔾ℍ𝕀𝕁𝕂𝕃𝕄ℕ𝕆ℙℚℝ𝕊𝕋𝕌𝕍𝕎𝕏𝕐ℤ"))
_CAL_MAP = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "𝒜ℬ𝒞𝒟ℰℱ𝒢ℋℐ𝒥𝒦ℒℳ𝒩𝒪𝒫𝒬ℛ𝒮𝒯𝒰𝒱𝒲𝒳𝒴𝒵"))

_BODY_RE = re.compile(r"<body[^>]*>(.*)</body>", re.IGNORECASE | re.DOTALL)
_PRE_BLOCK_RE = re.compile(r"<pre([^>]*)>(.*?)</pre>", re.IGNORECASE | re.DOTALL)
_MARGIN_LEFT_RE = re.compile(r"margin-left:\s*([^;\"']+)", re.IGNORECASE)
_INNER_CODE_SPAN_RE = re.compile(r'<span\s+style="[^"]*font-family:[^"]*">(.*?)</span>', re.IGNORECASE | re.DOTALL)
_BR_ONLY_RE = re.compile(r"^\s*<br\s*/?>\s*$", re.IGNORECASE)
_PLAIN_CODE_SPAN_RE = re.compile(r'<span\s+style="\s*font-family:[^;"]+;?\s*">([^<]*)</span>', re.IGNORECASE)
_STYLED_CODE_SPAN_RE = re.compile(r'<span\s+style="([^"]*?)font-family:[^;"]+;?([^"]*)">', re.IGNORECASE)
_QUOTE_RE = re.compile(r"<blockquote([^>]*)>")


def _split_top_level(body: str, delim: str) -> list[str]:
    parts: list[str] = []
    brace_depth = 0
    env_depth = 0
    seg_start = 0
    i = 0
    n = len(body)
    dlen = len(delim)
    while i < n:
        if body.startswith("\\begin", i):
            env_depth += 1
            i += 6
            continue
        if body.startswith("\\end", i):
            env_depth = max(0, env_depth - 1)
            i += 4
            continue
        ch = body[i]
        if ch == "{":
            brace_depth += 1
            i += 1
            continue
        if ch == "}":
            brace_depth = max(0, brace_depth - 1)
            i += 1
            continue
        if brace_depth == 0 and env_depth == 0 and body.startswith(delim, i):
            parts.append(body[seg_start:i])
            i += dlen
            seg_start = i
            continue
        if ch == "\\" and i + 1 < n and delim != "\\\\":
            i += 2
            continue
        i += 1
    parts.append(body[seg_start:])
    return parts


class _LatexParser:
    def __init__(self, src: str, display: bool = False, depth: int = 0, roman_mode: bool = False):
        self.src = src
        self.pos = 0
        self.display = display
        self.depth = depth
        self.roman_mode = roman_mode

    def _skip_spaces(self):
        while self.pos < len(self.src) and self.src[self.pos].isspace():
            self.pos += 1

    def _read_group(self) -> str:
        self._skip_spaces()
        if self.pos >= len(self.src):
            return ""
        if self.src[self.pos] == "{":
            self.pos += 1
            start = self.pos
            braces = 1
            while self.pos < len(self.src) and braces > 0:
                ch = self.src[self.pos]
                if ch == "\\" and self.pos + 1 < len(self.src):
                    self.pos += 2
                    continue
                if ch == "{":
                    braces += 1
                elif ch == "}":
                    braces -= 1
                if braces > 0:
                    self.pos += 1
            inner = self.src[start:self.pos]
            if self.pos < len(self.src) and self.src[self.pos] == "}":
                self.pos += 1
            return inner
        if self.src[self.pos] == "\\":
            start = self.pos
            self.pos += 1
            if self.pos < len(self.src) and self.src[self.pos].isalpha():
                while self.pos < len(self.src) and self.src[self.pos].isalpha():
                    self.pos += 1
            elif self.pos < len(self.src):
                self.pos += 1
            return self.src[start:self.pos]
        ch = self.src[self.pos]
        self.pos += 1
        return ch

    def _read_optional_bracket(self) -> str:
        self._skip_spaces()
        if self.pos >= len(self.src) or self.src[self.pos] != "[":
            return ""
        self.pos += 1
        start = self.pos
        level = 1
        while self.pos < len(self.src) and level > 0:
            if self.src[self.pos] == "[":
                level += 1
            elif self.src[self.pos] == "]":
                level -= 1
            if level > 0:
                self.pos += 1
        inner = self.src[start:self.pos]
        if self.pos < len(self.src) and self.src[self.pos] == "]":
            self.pos += 1
        return inner

    def _render_sub(self, sub: str, display: bool, roman_mode: bool = False) -> str:
        if self.depth >= 12:
            return html.escape(sub)
        return _LatexParser(sub, display=display, depth=self.depth + 1, roman_mode=roman_mode).parse_all()

    def _render_env(self, env_name: str, body: str) -> str:
        if env_name in ("equation", "equation*"):
            return self._render_sub(body, True)
        rows = _split_top_level(body, "\\\\")
        row_html: list[str] = []
        for raw_row in rows:
            row = raw_row.strip()
            if not row:
                continue
            cols = _split_top_level(row, "&")
            cells: list[str] = []
            for idx, col in enumerate(cols):
                align = "center"
                if env_name.startswith("align") or env_name == "cases":
                    align = "right" if (idx == 0 and env_name.startswith("align")) else "left"
                cells.append(
                    f'<td style="border:none;padding:2px 6px;text-align:{align};">'
                    f"{self._render_sub(col.strip(), False)}</td>"
                )
            row_html.append(f"<tr>{''.join(cells)}</tr>")

        delims = {
            "pmatrix": ("(", ")"),
            "bmatrix": ("[", "]"),
            "Bmatrix": ("{", "}"),
            "vmatrix": ("|", "|"),
            "Vmatrix": ("‖", "‖"),
            "cases": ("{", ""),
        }
        left_d, right_d = delims.get(env_name, ("", ""))
        inner = (
            '<table class="math-tbl" style="border:none;border-collapse:collapse;margin:0;'
            f'display:inline-table;vertical-align:middle;">{"".join(row_html)}</table>'
        )
        if not left_d and not right_d:
            return inner
        return (
            '<table class="math-tbl" style="border:none;border-collapse:collapse;margin:0;'
            'display:inline-table;vertical-align:middle;"><tr>'
            f'<td style="border:none;font-size:18px;padding:0 3px 0 0;vertical-align:middle;">{html.escape(left_d)}</td>'
            f'<td style="border:none;padding:0;vertical-align:middle;">{inner}</td>'
            f'<td style="border:none;font-size:18px;padding:0 0 0 3px;vertical-align:middle;">{html.escape(right_d)}</td>'
            "</tr></table>"
        )

    def _parse_environment(self) -> str:
        env_name = self._read_group().strip()
        begin_tag = f"\\begin{{{env_name}}}"
        end_tag = f"\\end{{{env_name}}}"
        start = self.pos
        nested = 1
        while self.pos < len(self.src) and nested > 0:
            next_begin = self.src.find(begin_tag, self.pos)
            next_end = self.src.find(end_tag, self.pos)
            if next_end < 0:
                self.pos = len(self.src)
                break
            if 0 <= next_begin < next_end:
                nested += 1
                self.pos = next_begin + len(begin_tag)
            else:
                nested -= 1
                if nested == 0:
                    body = self.src[start:next_end].strip()
                    self.pos = next_end + len(end_tag)
                    return self._render_env(env_name, body)
                self.pos = next_end + len(end_tag)
        return self._render_sub(self.src[start:], self.display)

    def _parse_command(self) -> str:
        self.pos += 1
        if self.pos >= len(self.src):
            return ""
        if self.src[self.pos] == "\\":
            self.pos += 1
            return "<br>"
        if self.src[self.pos].isalpha():
            start = self.pos
            while self.pos < len(self.src) and self.src[self.pos].isalpha():
                self.pos += 1
            cmd = self.src[start:self.pos]
        else:
            cmd = self.src[self.pos]
            self.pos += 1

        if cmd in ("left", "right", "big", "Big", "bigg", "Bigg", "limits", "nolimits", "displaystyle", "textstyle"):
            if cmd in ("left", "right"):
                self._skip_spaces()
                if self.pos < len(self.src) and self.src[self.pos] == ".":
                    self.pos += 1
            return ""
        if cmd == "begin":
            return self._parse_environment()
        if cmd in ("frac", "dfrac", "tfrac"):
            num_raw = self._read_group()
            den_raw = self._read_group()
            num_html = self._render_sub(num_raw, False)
            den_html = self._render_sub(den_raw, False)
            if self.display and cmd != "tfrac":
                return (
                    '<table class="math-tbl" style="border:none;border-collapse:collapse;display:inline-table;'
                    'vertical-align:middle;margin:0 3px;">'
                    f'<tr><td style="border:none;border-bottom:1px solid #334155;padding:0 4px 1px 4px;text-align:center;">{num_html}</td></tr>'
                    f'<tr><td style="border:none;padding:1px 4px 0 4px;text-align:center;">{den_html}</td></tr>'
                    "</table>"
                )
            left = num_html if (len(num_raw) <= 3 and " " not in num_raw and "+" not in num_raw) else f"({num_html})"
            right = den_html if (len(den_raw) <= 3 and " " not in den_raw and "+" not in den_raw) else f"({den_html})"
            return f"{left} / {right}"
        if cmd == "sqrt":
            deg = self._read_optional_bracket()
            body_raw = self._read_group()
            body_html = self._render_sub(body_raw, False)
            prefix = f"<sup>{self._render_sub(deg, False)}</sup>√" if deg else "√"
            return f"{prefix}{body_html}" if (len(body_raw) <= 2 and " " not in body_raw) else f"{prefix}({body_html})"
        if cmd in ("text", "textrm", "mathrm", "operatorname", "mbox"):
            return f'<span style="font-style:normal;">{html.escape(self._read_group())}</span>'
        if cmd == "mathbf":
            return f"<b>{self._render_sub(self._read_group(), False, roman_mode=True)}</b>"
        if cmd in ("boldsymbol", "bm"):
            return f"<b>{self._render_sub(self._read_group(), False, roman_mode=False)}</b>"
        if cmd == "mathit":
            return f"<i>{self._render_sub(self._read_group(), False, roman_mode=True)}</i>"
        if cmd == "mathbb":
            return "".join(_BB_MAP.get(c, html.escape(c)) for c in self._read_group().strip())
        if cmd in ("mathcal", "mathscr"):
            return "".join(_CAL_MAP.get(c, html.escape(c)) for c in self._read_group().strip())
        accents = {
            "hat": "\u0302", "widehat": "\u0302",
            "bar": "\u0304", "overline": "\u0304",
            "tilde": "\u0303", "widetilde": "\u0303",
            "vec": "\u20D7", "dot": "\u0307", "ddot": "\u0308",
        }
        if cmd in accents:
            return self._render_sub(self._read_group(), False) + accents[cmd]
        if cmd in _LATEX_SYMBOLS:
            val = _LATEX_SYMBOLS[cmd]
            if len(val) > 1 and val[0].isascii() and val[0].isalpha():
                return f'<span style="font-style:normal;">{html.escape(val)}</span>'
            return html.escape(val)
        return html.escape(cmd)

    def parse_all(self) -> str:
        out: list[str] = []
        n = len(self.src)
        while self.pos < n:
            ch = self.src[self.pos]
            if ch == "\\":
                out.append(self._parse_command())
            elif ch == "{":
                out.append(self._render_sub(self._read_group(), False))
            elif ch == "}":
                self.pos += 1
            elif ch == "^":
                self.pos += 1
                out.append(f"<sup>{self._render_sub(self._read_group(), False)}</sup>")
            elif ch == "_":
                self.pos += 1
                out.append(f"<sub>{self._render_sub(self._read_group(), False)}</sub>")
            elif ch == "-":
                self.pos += 1
                out.append("−")
            elif ("A" <= ch <= "Z") or ("a" <= ch <= "z"):
                self.pos += 1
                out.append(ch if self.roman_mode else f'<i class="math-var">{ch}</i>')
            else:
                self.pos += 1
                out.append(html.escape(ch))
        return "".join(out)


def render_latex_to_html(latex: str, display_mode: bool = False) -> str:
    return _LatexParser(latex.strip(), display=display_mode).parse_all()


def _extract_math_placeholders(markdown: str) -> tuple[str, list[tuple[str, str, bool]]]:
    prefix = "NPTMATH"
    while prefix in markdown:
        prefix += "X"

    tokens: list[tuple[str, str, bool]] = []
    out: list[str] = []
    n = len(markdown)
    i = 0
    in_fence = False
    fence_char = ""
    fence_len = 0
    at_line_start = True

    while i < n:
        ch = markdown[i]
        if at_line_start and ch in ("`", "~"):
            j = i
            while j < n and markdown[j] == ch:
                j += 1
            run = j - i
            if run >= 3:
                if not in_fence:
                    in_fence = True
                    fence_char = ch
                    fence_len = run
                elif ch == fence_char and run >= fence_len:
                    in_fence = False
                nl = markdown.find("\n", j)
                end = n if nl < 0 else nl + 1
                out.append(markdown[i:end])
                i = end
                at_line_start = True
                continue

        if in_fence:
            out.append(ch)
            at_line_start = (ch == "\n")
            i += 1
            continue

        if ch == "`":
            j = i
            while j < n and markdown[j] == "`":
                j += 1
            ticks = markdown[i:j]
            close_idx = markdown.find(ticks, j)
            if close_idx >= 0:
                end = close_idx + len(ticks)
                out.append(markdown[i:end])
                i = end
                at_line_start = False
                continue

        if ch == "$" and i + 1 < n and markdown[i + 1] == "$":
            close_idx = markdown.find("$$", i + 2)
            if close_idx > i + 2:
                ph = f"{prefix}BLOCK{len(tokens)}END"
                tokens.append((ph, markdown[i + 2:close_idx].strip(), True))
                out.append(f"\n\n{ph}\n\n")
                i = close_idx + 2
                at_line_start = False
                continue

        if ch == "\\" and i + 1 < n and markdown[i + 1] == "[":
            close_idx = markdown.find("\\]", i + 2)
            if close_idx > i + 2:
                ph = f"{prefix}BLOCK{len(tokens)}END"
                tokens.append((ph, markdown[i + 2:close_idx].strip(), True))
                out.append(f"\n\n{ph}\n\n")
                i = close_idx + 2
                at_line_start = False
                continue

        if ch == "\\" and i + 1 < n and markdown[i + 1] == "(":
            close_idx = markdown.find("\\)", i + 2)
            if close_idx > i + 2:
                ph = f"{prefix}INLINE{len(tokens)}END"
                tokens.append((ph, markdown[i + 2:close_idx].strip(), False))
                out.append(ph)
                i = close_idx + 2
                at_line_start = False
                continue

        if ch == "$" and (i == 0 or markdown[i - 1] != "\\") and i + 1 < n and not markdown[i + 1].isspace() and markdown[i + 1] != "$":
            close_idx = -1
            for k in range(i + 1, n):
                if markdown[k] == "\n" and k + 1 < n and markdown[k + 1] == "\n":
                    break
                if markdown[k] == "$" and markdown[k - 1] != "\\" and not markdown[k - 1].isspace():
                    if not (k + 1 < n and markdown[k + 1].isdigit()):
                        close_idx = k
                        break
            if close_idx > i + 1:
                expr = markdown[i + 1:close_idx].strip()
                has_math_op = any(op in expr for op in ("\\", "^", "_", "=", "+", "-", "<", ">", "*", "/"))
                looks_currency = bool(expr) and expr[0].isdigit() and (" " in expr) and not has_math_op
                if not looks_currency:
                    ph = f"{prefix}INLINE{len(tokens)}END"
                    tokens.append((ph, expr, False))
                    out.append(ph)
                    i = close_idx + 1
                    at_line_start = False
                    continue

        out.append(ch)
        at_line_start = (ch == "\n")
        i += 1

    return "".join(out), tokens


def shared_markdown_css() -> str:
    """返回数学公式与代码块的共享 CSS（供完整文档与 DictPanel 嵌入片段复用）。"""
    return (
        f"code, .code-inline {{ background-color: #f4f4f5; color: #1d4ed8; font-family: {_CODE_FONT_STACK}; font-size: 0.92em; padding: 1px 4px; }}"
        f"pre, .code-block {{ background-color: #f4f4f5; border: 1px solid #e4e4e7; padding: 8px 10px; margin: 8px 0; font-family: {_CODE_FONT_STACK}; font-size: 0.92em; white-space: pre-wrap; }}"
        f".math-inline, .math-inline b, .math-inline sub, .math-inline sup, .math-inline span, .math-inline td,"
        f".math-block, .math-block b, .math-block sub, .math-block sup, .math-block span, .math-block td {{ font-family: {_MATH_FONT_STACK}; }}"
        f".math-inline i, .math-block i {{ font-family: {_MATH_FONT_STACK}; font-style: italic; }}"
        f".math-inline i.math-var, .math-block i.math-var {{ font-family: {_MATH_VAR_FONT_STACK}; font-style: italic; }}"
        "table.math-tbl { border: none; margin: 0; }"
        "table.math-tbl td { border: none; padding: 0; }"
    )


def _merge_pre_blocks(body: str) -> str:
    out: list[str] = []
    last_end = 0
    run_lines: list[str] = []
    run_indent = ""
    in_run = False

    def flush() -> None:
        nonlocal in_run, run_indent
        if not in_run:
            return
        style_attr = f' style="margin:8px 0 8px {run_indent};"' if (run_indent and run_indent != "0px") else ""
        out.append(f'<pre class="code-block"{style_attr}>{chr(10).join(run_lines)}</pre>')
        run_lines.clear()
        run_indent = ""
        in_run = False

    for match in _PRE_BLOCK_RE.finditer(body):
        between = body[last_end:match.start()]
        attrs = match.group(1)
        ml_match = _MARGIN_LEFT_RE.search(attrs)
        indent = ml_match.group(1).strip() if ml_match else ""
        inner = match.group(2)
        if _BR_ONLY_RE.match(inner):
            inner = ""
        else:
            inner = _INNER_CODE_SPAN_RE.sub(r"\1", inner)

        if in_run and not between.strip() and indent == run_indent:
            run_lines.append(inner)
        else:
            flush()
            out.append(between)
            run_indent = indent
            run_lines.append(inner)
            in_run = True
        last_end = match.end()

    flush()
    out.append(body[last_end:])
    return "".join(out)


def _normalize_inline_code_spans(body: str) -> str:
    code_repl = f'<span style="\\1font-family:{_CODE_FONT_STACK};background-color:#f4f4f5;padding:1px 4px;\\2">'

    def transform(seg: str) -> str:
        seg = _PLAIN_CODE_SPAN_RE.sub(r'<code class="code-inline">\1</code>', seg)
        return _STYLED_CODE_SPAN_RE.sub(code_repl, seg)

    out: list[str] = []
    last_end = 0
    for match in _PRE_BLOCK_RE.finditer(body):
        out.append(transform(body[last_end:match.start()]))
        out.append(match.group(0))
        last_end = match.end()
    out.append(transform(body[last_end:]))
    return "".join(out)


def render_markdown_fragment(markdown: str) -> str:
    if not (markdown or "").strip():
        return ""
    prepared, tokens = _extract_math_placeholders(markdown)
    doc = QTextDocument()
    doc.setMarkdown(prepared, QTextDocument.MarkdownFeature.MarkdownDialectGitHub)
    raw_html = doc.toHtml()
    match = _BODY_RE.search(raw_html)
    body = match.group(1) if match else raw_html

    body = _merge_pre_blocks(body)
    body = _normalize_inline_code_spans(body)
    body = _QUOTE_RE.sub(
        '<blockquote style="border-left:3px solid #93c5fd;background:#f8fafc;'
        'margin:8px 0;padding:6px 12px;color:#3f3f46;">',
        body,
    )

    for ph, latex, display in tokens:
        math_html = render_latex_to_html(latex, display_mode=display)
        if display:
            block = (
                f'<div class="math-block" style="background:#f8fafc;border:1px solid #e2e8f0;padding:10px 14px;margin:8px 0;'
                f'text-align:center;font-family:{_MATH_FONT_STACK};font-size:1.18em;color:#0f172a;">{math_html}</div>'
            )
            wrapped_re = re.compile(
                rf"<p[^>]*>\s*(?:<span[^>]*>)?{re.escape(ph)}(?:</span>)?\s*</p>"
            )
            if wrapped_re.search(body):
                body = wrapped_re.sub(lambda _: block, body)
            else:
                body = body.replace(ph, block)
        else:
            inline = (
                f'<span class="math-inline" style="font-family:{_MATH_FONT_STACK};font-size:1.10em;color:#0f172a;">{math_html}</span>'
            )
            body = body.replace(ph, inline)
    return body


def render_markdown_document(
    markdown: str,
    font_family: str | None = None,
    font_size_pt: float = 12.0,
) -> str:
    body = render_markdown_fragment(markdown)
    if font_family:
        quoted = f'"{font_family}"' if (" " in font_family and not font_family.startswith(('"', "'"))) else font_family
        font_stack = quoted if "," in font_family else f"{quoted}, {_DEFAULT_CSS_FONT_STACK}"
    else:
        font_stack = _DEFAULT_CSS_FONT_STACK
    return (
        "<html><head><style>"
        f"body {{ font-family: {font_stack}; font-size: {font_size_pt:.1f}pt; color: #18181b; line-height: 1.6; margin: 0; padding: 0; }}"
        "p { margin: 4px 0 8px 0; }"
        "h1 { font-size: 1.35em; font-weight: 700; margin: 10px 0 6px 0; color: #09090b; }"
        "h2 { font-size: 1.2em; font-weight: 700; margin: 9px 0 5px 0; color: #09090b; }"
        "h3 { font-size: 1.08em; font-weight: 700; margin: 8px 0 4px 0; color: #18181b; }"
        "table { border-collapse: collapse; margin: 6px 0; }"
        "th, td { border: 1px solid #e4e4e7; padding: 4px 8px; }"
        "th { background-color: #f8fafc; font-weight: 700; }"
        f"{shared_markdown_css()}"
        f"</style></head><body>{body}</body></html>"
    )


__all__ = [
    "render_latex_to_html",
    "render_markdown_document",
    "render_markdown_fragment",
    "shared_markdown_css",
]
