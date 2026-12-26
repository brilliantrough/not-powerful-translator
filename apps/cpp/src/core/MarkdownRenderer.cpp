#include "core/MarkdownRenderer.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QTextDocument>
#include <QVector>

namespace MarkdownRenderer {

namespace {

constexpr const char *kMathFontStack =
    "'KaTeX_Main', 'KaTeX_Math', 'KaTeX_AMS', 'Cambria Math', 'STIX Two Math', 'Latin Modern Math', "
    "'DejaVu Math TeX Gyre', 'Times New Roman', 'Microsoft YaHei UI', 'Microsoft YaHei', "
    "'Noto Sans CJK SC', 'Source Han Sans SC', serif";

constexpr const char *kMathVarFontStack =
    "'KaTeX_Math', 'KaTeX_Main', 'Cambria Math', 'STIX Two Math', 'Latin Modern Math', "
    "'DejaVu Math TeX Gyre', 'Times New Roman', 'Microsoft YaHei UI', 'Microsoft YaHei', "
    "'Noto Sans CJK SC', 'Source Han Sans SC', serif";

constexpr const char *kCodeFontStack =
    "'Consolas', 'Cascadia Mono', 'JetBrains Mono', 'DejaVu Sans Mono', "
    "'Microsoft YaHei UI', 'Microsoft YaHei', 'Noto Sans CJK SC', 'Source Han Sans SC', monospace";

const QHash<QString, QString> &latexSymbolTable() {
    static const QHash<QString, QString> kSymbols = {
        // 希腊字母（小写）
        {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"},
        {"epsilon", "ϵ"}, {"varepsilon", "ε"}, {"zeta", "ζ"}, {"eta", "η"},
        {"theta", "θ"}, {"vartheta", "ϑ"}, {"iota", "ι"}, {"kappa", "κ"},
        {"lambda", "λ"}, {"mu", "μ"}, {"nu", "ν"}, {"xi", "ξ"},
        {"pi", "π"}, {"varpi", "ϖ"}, {"rho", "ρ"}, {"varrho", "ϱ"},
        {"sigma", "σ"}, {"varsigma", "ς"}, {"tau", "τ"}, {"upsilon", "υ"},
        {"phi", "ϕ"}, {"varphi", "φ"}, {"chi", "χ"}, {"psi", "ψ"}, {"omega", "ω"},
        // 希腊字母（大写）
        {"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"},
        {"Xi", "Ξ"}, {"Pi", "Π"}, {"Sigma", "Σ"}, {"Upsilon", "Υ"},
        {"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
        // 运算符与关系符
        {"times", "×"}, {"cdot", "⋅"}, {"cdots", "⋯"}, {"ldots", "…"}, {"dots", "…"},
        {"vdots", "⋮"}, {"ddots", "⋱"}, {"pm", "±"}, {"mp", "∓"}, {"div", "÷"},
        {"ast", "∗"}, {"star", "⋆"}, {"circ", "∘"}, {"bullet", "•"}, {"oplus", "⊕"}, {"otimes", "⊗"},
        {"le", "≤"}, {"leq", "≤"}, {"leqslant", "≤"},
        {"ge", "≥"}, {"geq", "≥"}, {"geqslant", "≥"},
        {"ne", "≠"}, {"neq", "≠"}, {"approx", "≈"}, {"equiv", "≡"},
        {"sim", "∼"}, {"simeq", "≃"}, {"cong", "≅"}, {"propto", "∝"},
        {"ll", "≪"}, {"gg", "≫"}, {"prec", "≺"}, {"succ", "≻"},
        {"preceq", "⪯"}, {"succeq", "⪰"}, {"perp", "⊥"}, {"parallel", "∥"},
        // 集合与逻辑
        {"in", "∈"}, {"notin", "∉"}, {"ni", "∋"},
        {"subset", "⊂"}, {"subseteq", "⊆"}, {"supset", "⊃"}, {"supseteq", "⊇"},
        {"cup", "∪"}, {"cap", "∩"}, {"bigcup", "⋃"}, {"bigcap", "⋂"},
        {"setminus", "∖"}, {"emptyset", "∅"}, {"varnothing", "∅"},
        {"forall", "∀"}, {"exists", "∃"}, {"nexists", "∄"}, {"neg", "¬"}, {"lnot", "¬"},
        {"land", "∧"}, {"wedge", "∧"}, {"lor", "∨"}, {"vee", "∨"}, {"top", "⊤"}, {"bot", "⊥"},
        {"therefore", "∴"}, {"because", "∵"},
        // 箭头
        {"to", "→"}, {"rightarrow", "→"}, {"longrightarrow", "⟶"},
        {"leftarrow", "←"}, {"longleftarrow", "⟵"}, {"leftrightarrow", "↔"},
        {"Rightarrow", "⇒"}, {"implies", "⇒"}, {"Leftarrow", "⇐"},
        {"Leftrightarrow", "⇔"}, {"iff", "⇔"}, {"mapsto", "↦"},
        {"uparrow", "↑"}, {"downarrow", "↓"},
        // 微积分与大型算符
        {"sum", "∑"}, {"prod", "∏"}, {"coprod", "∐"},
        {"int", "∫"}, {"iint", "∬"}, {"iiint", "∭"}, {"oint", "∮"},
        {"partial", "∂"}, {"nabla", "∇"}, {"infty", "∞"}, {"ell", "ℓ"}, {"hbar", "ℏ"},
        {"aleph", "ℵ"}, {"Re", "ℜ"}, {"Im", "ℑ"}, {"wp", "℘"}, {"angle", "∠"}, {"triangle", "△"},
        // 括号与空白
        {"langle", "⟨"}, {"rangle", "⟩"},
        {"lfloor", "⌊"}, {"rfloor", "⌋"}, {"lceil", "⌈"}, {"rceil", "⌉"},
        {"Vert", "‖"}, {"|", "‖"}, {"{", "{"}, {"}", "}"}, {"%", "%"}, {"_", "_"}, {"&", "&"}, {"#", "#"}, {"$","$"},
        {"quad", " "}, {"qquad", "  "}, {",", " "}, {";", " "}, {":", " "}, {" ", " "}, {"!", ""},
        // 常见函数名
        {"sin", "sin"}, {"cos", "cos"}, {"tan", "tan"}, {"cot", "cot"}, {"sec", "sec"}, {"csc", "csc"},
        {"arcsin", "arcsin"}, {"arccos", "arccos"}, {"arctan", "arctan"},
        {"sinh", "sinh"}, {"cosh", "cosh"}, {"tanh", "tanh"},
        {"exp", "exp"}, {"log", "log"}, {"ln", "ln"}, {"lg", "lg"},
        {"lim", "lim"}, {"limsup", "lim sup"}, {"liminf", "lim inf"},
        {"sup", "sup"}, {"inf", "inf"}, {"max", "max"}, {"min", "min"},
        {"argmax", "arg max"}, {"argmin", "arg min"}, {"arg", "arg"},
        {"det", "det"}, {"dim", "dim"}, {"deg", "deg"}, {"gcd", "gcd"}, {"hom", "hom"},
        {"ker", "ker"}, {"Pr", "Pr"}, {"tr", "tr"}, {"rank", "rank"}, {"diag", "diag"},
        {"softmax", "softmax"}, {"sigmoid", "sigmoid"}, {"ReLU", "ReLU"},
    };
    return kSymbols;
}

QString mapBlackboardBold(const QString &text) {
    static const QHash<QChar, QString> kBB = {
        {'A', "𝔸"}, {'B', "𝔹"}, {'C', "ℂ"}, {'D', "𝔻"}, {'E', "𝔼"}, {'F', "𝔽"},
        {'G', "𝔾"}, {'H', "ℍ"}, {'I', "𝕀"}, {'J', "𝕁"}, {'K', "𝕂"}, {'L', "𝕃"},
        {'M', "𝕄"}, {'N', "ℕ"}, {'O', "𝕆"}, {'P', "ℙ"}, {'Q', "ℚ"}, {'R', "ℝ"},
        {'S', "𝕊"}, {'T', "𝕋"}, {'U', "𝕌"}, {'V', "𝕍"}, {'W', "𝕎"}, {'X', "𝕏"},
        {'Y', "𝕐"}, {'Z', "ℤ"},
    };
    QString out;
    for (const QChar ch : text) {
        const auto it = kBB.constFind(ch);
        out += (it != kBB.constEnd()) ? it.value() : QString(ch).toHtmlEscaped();
    }
    return out;
}

QString mapCalligraphic(const QString &text) {
    static const QHash<QChar, QString> kCal = {
        {'A', "𝒜"}, {'B', "ℬ"}, {'C', "𝒞"}, {'D', "𝒟"}, {'E', "ℰ"}, {'F', "ℱ"},
        {'G', "𝒢"}, {'H', "ℋ"}, {'I', "ℐ"}, {'J', "𝒥"}, {'K', "𝒦"}, {'L', "ℒ"},
        {'M', "ℳ"}, {'N', "𝒩"}, {'O', "𝒪"}, {'P', "𝒫"}, {'Q', "𝒬"}, {'R', "ℛ"},
        {'S', "𝒮"}, {'T', "𝒯"}, {'U', "𝒰"}, {'V', "𝒱"}, {'W', "𝒲"}, {'X', "𝒳"},
        {'Y', "𝒴"}, {'Z', "𝒵"},
    };
    QString out;
    for (const QChar ch : text) {
        const auto it = kCal.constFind(ch);
        out += (it != kCal.constEnd()) ? it.value() : QString(ch).toHtmlEscaped();
    }
    return out;
}

struct LatexParser {
    QString src;
    int pos = 0;
    bool display = false;
    int depth = 0;
    bool romanMode = false;

    bool atEnd() const { return pos >= src.size(); }

    void skipSpaces() {
        while (!atEnd() && src.at(pos).isSpace())
            ++pos;
    }

    QString readRawGroup() {
        skipSpaces();
        if (atEnd())
            return {};
        if (src.at(pos) == '{') {
            ++pos;
            const int start = pos;
            int braces = 1;
            while (!atEnd() && braces > 0) {
                const QChar ch = src.at(pos);
                if (ch == '\\' && pos + 1 < src.size()) {
                    pos += 2;
                    continue;
                }
                if (ch == '{')
                    ++braces;
                else if (ch == '}')
                    --braces;
                if (braces > 0)
                    ++pos;
            }
            const QString inner = src.mid(start, pos - start);
            if (!atEnd() && src.at(pos) == '}')
                ++pos;
            return inner;
        }
        if (src.at(pos) == '\\') {
            const int start = pos++;
            if (!atEnd() && src.at(pos).isLetter()) {
                while (!atEnd() && src.at(pos).isLetter())
                    ++pos;
            } else if (!atEnd()) {
                ++pos;
            }
            return src.mid(start, pos - start);
        }
        return src.mid(pos++, 1);
    }

    QString readOptionalBracket() {
        skipSpaces();
        if (atEnd() || src.at(pos) != '[')
            return {};
        ++pos;
        const int start = pos;
        int level = 1;
        while (!atEnd() && level > 0) {
            if (src.at(pos) == '[')
                ++level;
            else if (src.at(pos) == ']')
                --level;
            if (level > 0)
                ++pos;
        }
        const QString inner = src.mid(start, pos - start);
        if (!atEnd() && src.at(pos) == ']')
            ++pos;
        return inner;
    }

    QString renderSub(const QString &subLatex, bool subDisplay, bool subRoman = false) const {
        if (depth >= 12)
            return subLatex.toHtmlEscaped();
        LatexParser child{subLatex, 0, subDisplay, depth + 1, subRoman};
        return child.parseAll();
    }

    static QStringList splitTopLevel(const QString &body, const QString &delim) {
        QStringList parts;
        int braceDepth = 0;
        int envDepth = 0;
        int segStart = 0;
        for (int i = 0; i < body.size();) {
            if (body.mid(i, 6) == QStringLiteral("\\begin")) {
                ++envDepth;
                i += 6;
                continue;
            }
            if (body.mid(i, 4) == QStringLiteral("\\end")) {
                if (envDepth > 0)
                    --envDepth;
                i += 4;
                continue;
            }
            if (body.at(i) == '{') {
                ++braceDepth;
                ++i;
                continue;
            }
            if (body.at(i) == '}') {
                if (braceDepth > 0)
                    --braceDepth;
                ++i;
                continue;
            }
            if (braceDepth == 0 && envDepth == 0 && body.mid(i, delim.size()) == delim) {
                parts << body.mid(segStart, i - segStart);
                i += delim.size();
                segStart = i;
                continue;
            }
            if (body.at(i) == '\\' && i + 1 < body.size() && delim != QStringLiteral("\\\\")) {
                i += 2;
                continue;
            }
            ++i;
        }
        parts << body.mid(segStart);
        return parts;
    }

    QString parseEnvironment() {
        const QString envName = readRawGroup().trimmed();
        const QString beginTag = QStringLiteral("\\begin{%1}").arg(envName);
        const QString endTag = QStringLiteral("\\end{%1}").arg(envName);
        const int start = pos;
        int nested = 1;
        while (!atEnd() && nested > 0) {
            const int nextBegin = src.indexOf(beginTag, pos);
            const int nextEnd = src.indexOf(endTag, pos);
            if (nextEnd < 0) {
                pos = src.size();
                break;
            }
            if (nextBegin >= 0 && nextBegin < nextEnd) {
                ++nested;
                pos = nextBegin + beginTag.size();
            } else {
                --nested;
                if (nested == 0) {
                    const QString body = src.mid(start, nextEnd - start).trimmed();
                    pos = nextEnd + endTag.size();
                    return renderEnvironmentBody(envName, body);
                }
                pos = nextEnd + endTag.size();
            }
        }
        return renderSub(src.mid(start), display);
    }

    QString renderEnvironmentBody(const QString &envName, const QString &body) const {
        if (envName == QStringLiteral("equation") || envName == QStringLiteral("equation*"))
            return renderSub(body, true);

        const QStringList rows = splitTopLevel(body, QStringLiteral("\\\\"));
        QStringList rowHtml;
        for (const QString &rawRow : rows) {
            const QString row = rawRow.trimmed();
            if (row.isEmpty())
                continue;
            const QStringList cols = splitTopLevel(row, QStringLiteral("&"));
            QStringList cellHtml;
            for (int c = 0; c < cols.size(); ++c) {
                QString align = QStringLiteral("center");
                if (envName.startsWith(QStringLiteral("align")) || envName == QStringLiteral("cases"))
                    align = (c == 0 && envName.startsWith(QStringLiteral("align"))) ? QStringLiteral("right") : QStringLiteral("left");
                cellHtml << QStringLiteral("<td style='border:none;padding:2px 6px;text-align:%1;'>%2</td>")
                                .arg(align, renderSub(cols.at(c).trimmed(), false));
            }
            rowHtml << QStringLiteral("<tr>%1</tr>").arg(cellHtml.join(QString()));
        }

        QString leftDelim;
        QString rightDelim;
        if (envName == QStringLiteral("pmatrix")) {
            leftDelim = QStringLiteral("(");
            rightDelim = QStringLiteral(")");
        } else if (envName == QStringLiteral("bmatrix")) {
            leftDelim = QStringLiteral("[");
            rightDelim = QStringLiteral("]");
        } else if (envName == QStringLiteral("Bmatrix")) {
            leftDelim = QStringLiteral("{");
            rightDelim = QStringLiteral("}");
        } else if (envName == QStringLiteral("vmatrix")) {
            leftDelim = QStringLiteral("|");
            rightDelim = QStringLiteral("|");
        } else if (envName == QStringLiteral("Vmatrix")) {
            leftDelim = QStringLiteral("‖");
            rightDelim = QStringLiteral("‖");
        } else if (envName == QStringLiteral("cases")) {
            leftDelim = QStringLiteral("{");
        }

        const QString innerTable = QStringLiteral("<table class='math-tbl' style='border:none;border-collapse:collapse;margin:0;display:inline-table;vertical-align:middle;'>%1</table>")
            .arg(rowHtml.join(QString()));
        if (leftDelim.isEmpty() && rightDelim.isEmpty())
            return innerTable;

        return QStringLiteral(
            "<table class='math-tbl' style='border:none;border-collapse:collapse;margin:0;display:inline-table;vertical-align:middle;'><tr>"
            "<td style='border:none;font-size:18px;padding:0 3px 0 0;vertical-align:middle;'>%1</td>"
            "<td style='border:none;padding:0;vertical-align:middle;'>%2</td>"
            "<td style='border:none;font-size:18px;padding:0 0 0 3px;vertical-align:middle;'>%3</td>"
            "</tr></table>")
            .arg(leftDelim.toHtmlEscaped(), innerTable, rightDelim.toHtmlEscaped());
    }

    QString parseCommand() {
        ++pos; // skip '\\'
        if (atEnd())
            return {};
        if (src.at(pos) == '\\') {
            ++pos;
            return QStringLiteral("<br>");
        }
        QString cmd;
        if (src.at(pos).isLetter()) {
            const int start = pos;
            while (!atEnd() && src.at(pos).isLetter())
                ++pos;
            cmd = src.mid(start, pos - start);
        } else {
            cmd = src.mid(pos++, 1);
        }

        if (cmd == QStringLiteral("left") || cmd == QStringLiteral("right")
            || cmd == QStringLiteral("big") || cmd == QStringLiteral("Big")
            || cmd == QStringLiteral("bigg") || cmd == QStringLiteral("Bigg")
            || cmd == QStringLiteral("limits") || cmd == QStringLiteral("nolimits")
            || cmd == QStringLiteral("displaystyle") || cmd == QStringLiteral("textstyle")) {
            if (cmd == QStringLiteral("left") || cmd == QStringLiteral("right")) {
                skipSpaces();
                if (!atEnd() && src.at(pos) == '.')
                    ++pos;
            }
            return {};
        }

        if (cmd == QStringLiteral("begin"))
            return parseEnvironment();

        if (cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) {
            const QString numRaw = readRawGroup();
            const QString denRaw = readRawGroup();
            const QString numHtml = renderSub(numRaw, false);
            const QString denHtml = renderSub(denRaw, false);
            if (display && cmd != QStringLiteral("tfrac")) {
                return QStringLiteral(
                    "<table class='math-tbl' style='border:none;border-collapse:collapse;display:inline-table;vertical-align:middle;margin:0 3px;'>"
                    "<tr><td style='border:none;border-bottom:1px solid #334155;padding:0 4px 1px 4px;text-align:center;'>%1</td></tr>"
                    "<tr><td style='border:none;padding:1px 4px 0 4px;text-align:center;'>%2</td></tr>"
                    "</table>")
                    .arg(numHtml, denHtml);
            }
            const bool simpleNum = numRaw.size() <= 3 && !numRaw.contains(' ') && !numRaw.contains('+');
            const bool simpleDen = denRaw.size() <= 3 && !denRaw.contains(' ') && !denRaw.contains('+');
            const QString left = simpleNum ? numHtml : QStringLiteral("(%1)").arg(numHtml);
            const QString right = simpleDen ? denHtml : QStringLiteral("(%1)").arg(denHtml);
            return QStringLiteral("%1 / %2").arg(left, right);
        }

        if (cmd == QStringLiteral("sqrt")) {
            const QString deg = readOptionalBracket();
            const QString bodyRaw = readRawGroup();
            const QString bodyHtml = renderSub(bodyRaw, false);
            const QString prefix = deg.isEmpty()
                ? QStringLiteral("√")
                : QStringLiteral("<sup>%1</sup>√").arg(renderSub(deg, false));
            const bool simple = bodyRaw.size() <= 2 && !bodyRaw.contains(' ');
            return simple
                ? QStringLiteral("%1%2").arg(prefix, bodyHtml)
                : QStringLiteral("%1(%2)").arg(prefix, bodyHtml);
        }

        if (cmd == QStringLiteral("text") || cmd == QStringLiteral("textrm")
            || cmd == QStringLiteral("mathrm") || cmd == QStringLiteral("operatorname")
            || cmd == QStringLiteral("mbox")) {
            const QString content = readRawGroup();
            return QStringLiteral("<span style='font-style:normal;'>%1</span>").arg(content.toHtmlEscaped());
        }
        if (cmd == QStringLiteral("mathbf")) {
            return QStringLiteral("<b>%1</b>").arg(renderSub(readRawGroup(), false, true));
        }
        if (cmd == QStringLiteral("boldsymbol") || cmd == QStringLiteral("bm")) {
            return QStringLiteral("<b>%1</b>").arg(renderSub(readRawGroup(), false, false));
        }
        if (cmd == QStringLiteral("mathit")) {
            return QStringLiteral("<i>%1</i>").arg(renderSub(readRawGroup(), false, true));
        }
        if (cmd == QStringLiteral("mathbb")) {
            return mapBlackboardBold(readRawGroup().trimmed());
        }
        if (cmd == QStringLiteral("mathcal") || cmd == QStringLiteral("mathscr")) {
            return mapCalligraphic(readRawGroup().trimmed());
        }
        if (cmd == QStringLiteral("hat") || cmd == QStringLiteral("widehat")) {
            return renderSub(readRawGroup(), false) + QStringLiteral("\u0302");
        }
        if (cmd == QStringLiteral("bar") || cmd == QStringLiteral("overline")) {
            return renderSub(readRawGroup(), false) + QStringLiteral("\u0304");
        }
        if (cmd == QStringLiteral("tilde") || cmd == QStringLiteral("widetilde")) {
            return renderSub(readRawGroup(), false) + QStringLiteral("\u0303");
        }
        if (cmd == QStringLiteral("vec")) {
            return renderSub(readRawGroup(), false) + QStringLiteral("\u20D7");
        }
        if (cmd == QStringLiteral("dot")) {
            return renderSub(readRawGroup(), false) + QStringLiteral("\u0307");
        }
        if (cmd == QStringLiteral("ddot")) {
            return renderSub(readRawGroup(), false) + QStringLiteral("\u0308");
        }

        const auto &syms = latexSymbolTable();
        const auto it = syms.constFind(cmd);
        if (it != syms.constEnd()) {
            const QString val = it.value();
            // 多字母数学函数名（sin/cos/log/lim 等）按排版规范保持正体
            if (val.size() > 1 && val.at(0).isLetter() && val.at(0).unicode() < 128)
                return QStringLiteral("<span style=\"font-style:normal;\">%1</span>").arg(val.toHtmlEscaped());
            return val.toHtmlEscaped();
        }

        // 未知命令按原名显示，不静默吞掉语义
        return cmd.toHtmlEscaped();
    }

    QString parseAll() {
        QString out;
        while (!atEnd()) {
            const QChar ch = src.at(pos);
            if (ch == '\\') {
                out += parseCommand();
            } else if (ch == '{') {
                out += renderSub(readRawGroup(), false);
            } else if (ch == '}') {
                ++pos;
            } else if (ch == '^') {
                ++pos;
                out += QStringLiteral("<sup>%1</sup>").arg(renderSub(readRawGroup(), false));
            } else if (ch == '_') {
                ++pos;
                out += QStringLiteral("<sub>%1</sub>").arg(renderSub(readRawGroup(), false));
            } else if (ch == '-') {
                ++pos;
                out += QStringLiteral("−");
            } else if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) {
                // LaTeX 数学排版习惯：拉丁变量字母用 KaTeX_Math 斜体，正体命令/数字/算符保持正体
                ++pos;
                if (romanMode)
                    out += QString(ch);
                else
                    out += QStringLiteral("<i class=\"math-var\">%1</i>").arg(ch);
            } else {
                ++pos;
                out += QString(ch).toHtmlEscaped();
            }
        }
        return out;
    }
};

struct MathToken {
    QString placeholder;
    QString latex;
    bool display = false;
};

// 从 Markdown 提取公式为占位符，跳过代码块与行内代码，并避免把 $10/$20 货币误当公式
QString extractMathPlaceholders(const QString &markdown, QVector<MathToken> &tokens) {
    QString prefix = QStringLiteral("NPTMATH");
    while (markdown.contains(prefix))
        prefix += QLatin1Char('X');

    QString out;
    out.reserve(markdown.size() + 64);

    const int n = markdown.size();
    int i = 0;
    bool inFence = false;
    QChar fenceChar;
    int fenceLen = 0;
    bool atLineStart = true;

    while (i < n) {
        const QChar ch = markdown.at(i);

        // 1. 围栏代码块（``` 或 ~~~）原样放行
        if (atLineStart && (ch == '`' || ch == '~')) {
            int j = i;
            while (j < n && markdown.at(j) == ch)
                ++j;
            const int run = j - i;
            if (run >= 3) {
                if (!inFence) {
                    inFence = true;
                    fenceChar = ch;
                    fenceLen = run;
                } else if (ch == fenceChar && run >= fenceLen) {
                    inFence = false;
                }
                const int nl = markdown.indexOf('\n', j);
                const int end = (nl < 0) ? n : (nl + 1);
                out += markdown.mid(i, end - i);
                i = end;
                atLineStart = true;
                continue;
            }
        }

        if (inFence) {
            out += ch;
            atLineStart = (ch == '\n');
            ++i;
            continue;
        }

        // 2. 行内代码（`...`）原样放行
        if (ch == '`') {
            int j = i;
            while (j < n && markdown.at(j) == '`')
                ++j;
            const QString ticks = markdown.mid(i, j - i);
            const int closeIdx = markdown.indexOf(ticks, j);
            if (closeIdx >= 0) {
                const int end = closeIdx + ticks.size();
                out += markdown.mid(i, end - i);
                i = end;
                atLineStart = false;
                continue;
            }
        }

        // 3. 块级公式 $$...$$
        if (ch == '$' && i + 1 < n && markdown.at(i + 1) == '$') {
            const int closeIdx = markdown.indexOf(QStringLiteral("$$"), i + 2);
            if (closeIdx > i + 2) {
                const QString expr = markdown.mid(i + 2, closeIdx - (i + 2)).trimmed();
                const QString ph = QStringLiteral("%1BLOCK%2END").arg(prefix).arg(tokens.size());
                tokens.push_back({ph, expr, true});
                out += QStringLiteral("\n\n") + ph + QStringLiteral("\n\n");
                i = closeIdx + 2;
                atLineStart = false;
                continue;
            }
        }

        // 4. 块级公式 \[...\]
        if (ch == '\\' && i + 1 < n && markdown.at(i + 1) == '[') {
            const int closeIdx = markdown.indexOf(QStringLiteral("\\]"), i + 2);
            if (closeIdx > i + 2) {
                const QString expr = markdown.mid(i + 2, closeIdx - (i + 2)).trimmed();
                const QString ph = QStringLiteral("%1BLOCK%2END").arg(prefix).arg(tokens.size());
                tokens.push_back({ph, expr, true});
                out += QStringLiteral("\n\n") + ph + QStringLiteral("\n\n");
                i = closeIdx + 2;
                atLineStart = false;
                continue;
            }
        }

        // 5. 行内公式 \(...\)
        if (ch == '\\' && i + 1 < n && markdown.at(i + 1) == '(') {
            const int closeIdx = markdown.indexOf(QStringLiteral("\\)"), i + 2);
            if (closeIdx > i + 2) {
                const QString expr = markdown.mid(i + 2, closeIdx - (i + 2)).trimmed();
                const QString ph = QStringLiteral("%1INLINE%2END").arg(prefix).arg(tokens.size());
                tokens.push_back({ph, expr, false});
                out += ph;
                i = closeIdx + 2;
                atLineStart = false;
                continue;
            }
        }

        // 6. 行内公式 $...$（要求首尾非空白、不跨空行、未转义）
        if (ch == '$' && (i == 0 || markdown.at(i - 1) != '\\') && i + 1 < n && !markdown.at(i + 1).isSpace() && markdown.at(i + 1) != '$') {
            int closeIdx = -1;
            for (int k = i + 1; k < n; ++k) {
                if (markdown.at(k) == '\n' && k + 1 < n && markdown.at(k + 1) == '\n')
                    break;
                if (markdown.at(k) == '$' && markdown.at(k - 1) != '\\' && !markdown.at(k - 1).isSpace()) {
                    const bool followedByDigit = (k + 1 < n && markdown.at(k + 1).isDigit());
                    if (!followedByDigit) {
                        closeIdx = k;
                        break;
                    }
                }
            }
            if (closeIdx > i + 1) {
                const QString expr = markdown.mid(i + 1, closeIdx - (i + 1)).trimmed();
                const bool hasMathOp = expr.contains('\\') || expr.contains('^') || expr.contains('_')
                    || expr.contains('=') || expr.contains('+') || expr.contains('-')
                    || expr.contains('<') || expr.contains('>') || expr.contains('*') || expr.contains('/');
                const bool looksLikeCurrencySpan = !expr.isEmpty() && expr.at(0).isDigit()
                    && expr.contains(QLatin1Char(' ')) && !hasMathOp;
                if (!looksLikeCurrencySpan) {
                    const QString ph = QStringLiteral("%1INLINE%2END").arg(prefix).arg(tokens.size());
                    tokens.push_back({ph, expr, false});
                    out += ph;
                    i = closeIdx + 1;
                    atLineStart = false;
                    continue;
                }
            }
        }

        out += ch;
        atLineStart = (ch == '\n');
        ++i;
    }

    return out;
}

QString extractBodyInnerHtml(const QString &qtHtml) {
    static const QRegularExpression bodyRe(
        QStringLiteral("<body[^>]*>(.*)</body>"),
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    const auto m = bodyRe.match(qtHtml);
    return m.hasMatch() ? m.captured(1) : qtHtml;
}

QString mergePreBlocks(const QString &html) {
    static const QRegularExpression preRe(
        QStringLiteral("<pre([^>]*)>(.*?)</pre>"),
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression marginLeftRe(
        QStringLiteral("margin-left:\\s*([^;\"']+)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression innerSpanRe(
        QStringLiteral("<span\\s+style=\"[^\"]*font-family:[^\"]*\">(.*?)</span>"),
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression brOnlyRe(
        QStringLiteral("^\\s*<br\\s*/?>\\s*$"),
        QRegularExpression::CaseInsensitiveOption);

    QString out;
    out.reserve(html.size());
    int lastEnd = 0;

    QStringList runLines;
    QString runIndent;
    bool inRun = false;

    auto flushRun = [&]() {
        if (!inRun)
            return;
        const QString styleAttr = (!runIndent.isEmpty() && runIndent != QStringLiteral("0px"))
            ? QStringLiteral(" style=\"margin:8px 0 8px %1;\"").arg(runIndent)
            : QString();
        out += QStringLiteral("<pre class=\"code-block\"%1>%2</pre>")
            .arg(styleAttr, runLines.join(QLatin1Char('\n')));
        runLines.clear();
        runIndent.clear();
        inRun = false;
    };

    auto it = preRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString between = html.mid(lastEnd, m.capturedStart() - lastEnd);
        const QString attrs = m.captured(1);
        const auto mlMatch = marginLeftRe.match(attrs);
        const QString indent = mlMatch.hasMatch() ? mlMatch.captured(1).trimmed() : QString();

        QString inner = m.captured(2);
        if (brOnlyRe.match(inner).hasMatch()) {
            inner.clear();
        } else {
            inner.replace(innerSpanRe, QStringLiteral("\\1"));
        }

        if (inRun && between.trimmed().isEmpty() && indent == runIndent) {
            runLines << inner;
        } else {
            flushRun();
            out += between;
            runIndent = indent;
            runLines << inner;
            inRun = true;
        }
        lastEnd = m.capturedEnd();
    }
    flushRun();
    out += html.mid(lastEnd);
    return out;
}

QString normalizeInlineCodeSpans(QString html) {
    // 仅在插入数学公式前调用：此时 Qt QTextDocument::toHtml() 仅对行内代码生成 font-family 内联样式
    static const QRegularExpression plainCodeSpanRe(
        QStringLiteral("<span\\s+style=\"\\s*font-family:[^;\"]+;?\\s*\">([^<]*)</span>"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression styledCodeSpanRe(
        QStringLiteral("<span\\s+style=\"([^\"]*?)font-family:[^;\"]+;?([^\"]*)\">"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression preBlockRe(
        QStringLiteral("<pre\\b[^>]*>.*?</pre>"),
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);

    const QString codeRepl = QStringLiteral("<span style=\"\\1font-family:%1;background-color:#f4f4f5;padding:1px 4px;\\2\">")
        .arg(QString::fromLatin1(kCodeFontStack));

    auto transformSegment = [&](QString seg) {
        seg.replace(plainCodeSpanRe, QStringLiteral("<code class=\"code-inline\">\\1</code>"));
        seg.replace(styledCodeSpanRe, codeRepl);
        return seg;
    };

    QString out;
    out.reserve(html.size());
    int lastEnd = 0;
    auto it = preBlockRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        out += transformSegment(html.mid(lastEnd, m.capturedStart() - lastEnd));
        out += m.captured(0);
        lastEnd = m.capturedEnd();
    }
    out += transformSegment(html.mid(lastEnd));
    return out;
}

QString polishMarkdownHtml(QString bodyHtml, const QVector<MathToken> &tokens) {
    // 1. 合并 Qt 逐行拆分的 <pre> 代码块并替换其硬编码的 Courier New / monospace
    bodyHtml = mergePreBlocks(bodyHtml);
    bodyHtml = normalizeInlineCodeSpans(std::move(bodyHtml));
    bodyHtml.replace(
        QRegularExpression(QStringLiteral("<blockquote([^>]*)>")),
        QStringLiteral("<blockquote style=\"border-left:3px solid #93c5fd;background:#f8fafc;margin:8px 0;padding:6px 12px;color:#3f3f46;\">"));

    // 2. 回填数学公式（使用 class + 显式样式，配合 sharedStylesheet 解决 Qt 子标签样式继承丢失问题）
    for (const MathToken &tok : tokens) {
        const QString mathHtml = renderLatexToHtml(tok.latex, tok.display);
        if (tok.display) {
            const QString block = QStringLiteral(
                "<div class=\"math-block\" style=\"background:#f8fafc;border:1px solid #e2e8f0;padding:10px 14px;margin:8px 0;"
                "text-align:center;font-family:%1;font-size:1.18em;color:#0f172a;\">%2</div>")
                .arg(QString::fromLatin1(kMathFontStack), mathHtml);
            // 去掉占位符外层多余的 <p> 包装（若有）
            const QRegularExpression wrappedRe(
                QStringLiteral("<p[^>]*>\\s*(?:<span[^>]*>)?%1(?:</span>)?\\s*</p>").arg(QRegularExpression::escape(tok.placeholder)));
            const QRegularExpressionMatch wrappedMatch = wrappedRe.match(bodyHtml);
            if (wrappedMatch.hasMatch())
                bodyHtml.replace(wrappedMatch.capturedStart(), wrappedMatch.capturedLength(), block);
            else
                bodyHtml.replace(tok.placeholder, block);
        } else {
            const QString inlineSpan = QStringLiteral(
                "<span class=\"math-inline\" style=\"font-family:%1;font-size:1.10em;color:#0f172a;\">%2</span>")
                .arg(QString::fromLatin1(kMathFontStack), mathHtml);
            bodyHtml.replace(tok.placeholder, inlineSpan);
        }
    }
    return bodyHtml;
}

} // namespace

QString sharedStylesheet() {
    const QString mathStack = QString::fromLatin1(kMathFontStack);
    const QString mathVarStack = QString::fromLatin1(kMathVarFontStack);
    const QString codeStack = QString::fromLatin1(kCodeFontStack);
    return QStringLiteral(
        "code, .code-inline { background-color: #f4f4f5; color: #1d4ed8; font-family: %1; font-size: 0.92em; padding: 1px 4px; }"
        "pre, .code-block { background-color: #f4f4f5; border: 1px solid #e4e4e7; padding: 8px 10px; margin: 8px 0; font-family: %1; font-size: 0.92em; white-space: pre-wrap; }"
        ".math-inline, .math-inline b, .math-inline sub, .math-inline sup, .math-inline span, .math-inline td,"
        ".math-block, .math-block b, .math-block sub, .math-block sup, .math-block span, .math-block td { font-family: %2; }"
        ".math-inline i, .math-block i { font-family: %2; font-style: italic; }"
        ".math-inline i.math-var, .math-block i.math-var { font-family: %3; font-style: italic; }"
        "table.math-tbl { border: none; margin: 0; }"
        "table.math-tbl td { border: none; padding: 0; }")
        .arg(codeStack, mathStack, mathVarStack);
}

QString renderLatexToHtml(const QString &latex, bool displayMode) {
    LatexParser parser{latex.trimmed(), 0, displayMode, 0, false};
    return parser.parseAll();
}

QString renderMarkdownFragment(const QString &markdown) {
    if (markdown.trimmed().isEmpty())
        return {};
    QVector<MathToken> tokens;
    const QString prepared = extractMathPlaceholders(markdown, tokens);

    QTextDocument doc;
    doc.setMarkdown(prepared, QTextDocument::MarkdownDialectGitHub);
    const QString inner = extractBodyInnerHtml(doc.toHtml());
    return polishMarkdownHtml(inner, tokens);
}

QString buildDocumentFontStack(const QString &fontFamily) {
    static const QString kFallback = QStringLiteral(
        "\"Microsoft YaHei UI\", \"Microsoft YaHei\", \"Noto Sans CJK SC\", \"Source Han Sans SC\", sans-serif");
    const QString trimmed = fontFamily.trimmed();
    if (trimmed.isEmpty())
        return kFallback;
    if (trimmed.contains(QLatin1Char(',')))
        return trimmed;
    const QString quoted = (trimmed.contains(QLatin1Char(' ')) && !trimmed.startsWith(QLatin1Char('"')) && !trimmed.startsWith(QLatin1Char('\'')))
        ? QStringLiteral("\"%1\"").arg(trimmed)
        : trimmed;
    return QStringLiteral("%1, %2").arg(quoted, kFallback);
}

QString renderMarkdownDocument(const QString &markdown, const QString &fontFamily, double fontSizePt) {
    const QString body = renderMarkdownFragment(markdown);
    const QString fontStack = buildDocumentFontStack(fontFamily);
    return QStringLiteral(
        "<html><head><style>"
        "body { font-family: %1; font-size: %2pt; color: #18181b; line-height: 1.6; margin: 0; padding: 0; }"
        "p { margin: 4px 0 8px 0; }"
        "h1 { font-size: 1.35em; font-weight: 700; margin: 10px 0 6px 0; color: #09090b; }"
        "h2 { font-size: 1.2em; font-weight: 700; margin: 9px 0 5px 0; color: #09090b; }"
        "h3 { font-size: 1.08em; font-weight: 700; margin: 8px 0 4px 0; color: #18181b; }"
        "table { border-collapse: collapse; margin: 6px 0; }"
        "th, td { border: 1px solid #e4e4e7; padding: 4px 8px; }"
        "th { background-color: #f8fafc; font-weight: 700; }"
        "%3"
        "</style></head><body>%4</body></html>")
        .arg(fontStack)
        .arg(fontSizePt, 0, 'f', 1)
        .arg(sharedStylesheet(), body);
}

} // namespace MarkdownRenderer
