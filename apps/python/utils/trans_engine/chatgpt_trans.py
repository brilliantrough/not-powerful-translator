r"""
Author: brilliantrough pzyinnju@163.com
Date: 2023-06-29 18:37:40
LastEditors: brilliantrough pzyinnju@163.com
LastEditTime: 2023-07-10 20:15:29
FilePath: \not-powerful-translator\chatgpt_trans.py
Description: 定义 ChatGPT 翻译类，支持流式输出与学术/网页公式还原预设提示词。

Copyright (c) 2023 by {brilliantrough pzyinnju@163.com}, All Rights Reserved.
"""

from urllib.parse import urlsplit, urlunsplit
import json
from .network import NetworkEngine

PROMPT_WEB_ACADEMIC_EN2ZH = (
    "你是专业的中文技术与学术翻译助手。用户输入通常直接划词或复制自已渲染的网页、技术文档或论文 PDF，"
    "纯文本提取往往存在格式失真，例如：数学公式被拆成纵向逐行单个字符/上下标、MathJax/KaTeX 公式出现视觉文本与 MathML 重复拷贝、"
    "句子中间夹杂异常断行或连字符断词。\n"
    "请按以下要求处理：\n"
    "1. 先准确判断并还原失真格式：合并异常断行与断词，去除网页公式重复拷贝，将纵向拆散的数学符号/上下标/分式/求和等还原为规范的 LaTeX 数学公式。\n"
    "2. 将文本忠实、流畅、专业地翻译为自然中文，准确保留专业术语、代码标识符和变量名。\n"
    "3. 直接以整洁的 Markdown 格式输出：行内公式用 $...$，独立公式块用 $$...$$，代码标识符用 `...`，保留原有的列表、加粗与段落层级。\n"
    "4. 只输出最终译文，不要寒暄、不要解释过程，也不要把整段译文包在 ```markdown 代码块中。"
)

PROMPT_WEB_ACADEMIC_ZH2EN = (
    "You are a professional English technical and academic translator. User input is often copied or selected directly "
    "from rendered webpages, documentation, or PDFs, so it may contain extraction artifacts such as stray line breaks, "
    "verticalized single-character-per-line math symbols, or duplicated MathJax/KaTeX formula fragments.\n"
    "Follow these rules:\n"
    "1. First reconstruct broken prose and deduplicate/reassemble broken math fragments into clean LaTeX.\n"
    "2. Translate faithfully into idiomatic, natural English while preserving technical terminology and symbols.\n"
    "3. Output clean Markdown directly: use $...$ for inline math, $$...$$ for display equations, and `...` for code identifiers.\n"
    "4. Output ONLY the final translated Markdown—no preamble, no explanations, and do not wrap the entire output in a ```markdown fence."
)

PROMPT_GENERAL_EN2ZH = (
    "你是专业的中文翻译助手。请将用户输入流畅、准确地翻译为自然中文，自动合并复制产生的多余断行，"
    "保留原有段落、列表、加粗、代码与数学公式（使用 Markdown 与 $...$/$$...$$ 表示）。"
    "只输出最终译文，不要附加解释或寒暄，也不要用 ```markdown 包裹整段译文。"
)

PROMPT_GENERAL_ZH2EN = (
    "You are a professional English translator. Translate the user's text into smooth, idiomatic English, "
    "fixing stray line breaks while preserving paragraphs, lists, emphasis, code, and LaTeX math ($...$ / $$...$$) in clean Markdown. "
    "Output only the translation without explanations or outer ```markdown fences."
)

prompt_en2zh = PROMPT_WEB_ACADEMIC_EN2ZH
prompt_zh2en = PROMPT_WEB_ACADEMIC_ZH2EN

prompt_sst = """
You need to translate the English I provide you into Chinese. Note that the English translation I provide you is marked with each block separated by carriage returns. Please translate it for me by block, retaining the detailed structure, that is, retaining the original carriage returns.
In addition, some texts are recognized from screenshots, and there will be some recognition errors. For example, the dots in the screenshots are recognized as e, etc. Please distinguish and translate them properly, and still maintain the same structure.
"""


def build_system_prompt(src: str, preset: str = "web_academic", custom_prompt: str = "") -> str:
    en2zh = (src == "en")
    mode = (preset or "web_academic").strip().lower()
    if mode == "custom" and (custom_prompt or "").strip():
        return custom_prompt.strip()
    if mode == "general":
        return PROMPT_GENERAL_EN2ZH if en2zh else PROMPT_GENERAL_ZH2EN
    return PROMPT_WEB_ACADEMIC_EN2ZH if en2zh else PROMPT_WEB_ACADEMIC_ZH2EN


class ChatGPT(NetworkEngine):
    def __init__(
        self,
        api_base: str = "https://api.openai.com/v1",
        api_key: str = "",
        stream_flag: bool = False,
        model: str = "gpt-4o-mini",
        prompt_preset: str = "web_academic",
        custom_prompt: str = "",
    ):
        super().__init__()
        self.stream_flag = stream_flag
        self.api_key = api_key
        base_url = urlsplit(api_base)
        base_path = base_url.path.rstrip("/")
        self.url = urlunsplit(base_url._replace(path=base_path + "/chat/completions"))
        self.model = model
        self.prompt_preset = prompt_preset
        self.custom_prompt = custom_prompt

    def chatgpt(self, prompt, text, stream=False):
        stream = stream or self.stream_flag
        headers = {
            "Authorization": f"Bearer {self.api_key}",
            "Content-Type": "application/json",
            "Accept": "text/event-stream" if stream else "application/json",
        }
        data = {
            "model": self.model,
            "messages": [
                {"role": "system", "content": prompt},
                {"role": "user", "content": text},
            ],
            "stream": stream,
        }
        if stream:
            data["temperature"] = 0.5
        return self.send(
            "POST",
            lambda response: response["choices"][0]["message"]["content"],
            body=json.dumps(data).encode(),
            headers=headers,
            stream=stream,
            attempts=3,
        )

    def chatgpt_zh2en(self, text: str, stream: bool = False, sst: bool = False):
        prompt = build_system_prompt("zh", self.prompt_preset, self.custom_prompt)
        return self.chatgpt(prompt, text, stream=stream)

    def chatgpt_en2zh(self, text: str, stream: bool = False, sst: bool = False):
        if sst:
            return self.chatgpt(prompt_sst, text)
        prompt = build_system_prompt("en", self.prompt_preset, self.custom_prompt)
        return self.chatgpt(prompt, text, stream=stream)

    def en2zh(self, text: str):
        return self.chatgpt_en2zh(text)

    def zh2en(self, text: str):
        return self.chatgpt_zh2en(text)
