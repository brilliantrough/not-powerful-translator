#ifndef NOT_POWERFUL_TRANSLATOR_MARKDOWNRENDERER_H
#define NOT_POWERFUL_TRANSLATOR_MARKDOWNRENDERER_H

#include <QString>

namespace MarkdownRenderer {

// 返回数学公式与代码块的共享 CSS（供完整文档与 DictPanel 嵌入片段复用）
QString sharedStylesheet();

// 将单段 LaTeX 数学表达式转为 Qt QTextDocument 兼容的富文本 HTML
QString renderLatexToHtml(const QString &latex, bool displayMode);

// 将含行内/块级 LaTeX 公式的 Markdown 转为完整 HTML 文档（用于 QTextBrowser）
QString renderMarkdownDocument(const QString &markdown, const QString &fontFamily, double fontSizePt);

// 将含公式的 Markdown 转为适合嵌入卡片的 HTML 片段（不含外层 <html>/<body>）
QString renderMarkdownFragment(const QString &markdown);

} // namespace MarkdownRenderer

#endif // NOT_POWERFUL_TRANSLATOR_MARKDOWNRENDERER_H
