r"""
Author: brilliantrough pzyinnju@163.com
Date: 2023-06-29 18:37:40
LastEditors: brilliantrough pzyinnju@163.com
LastEditTime: 2023-07-10 20:15:29
FilePath: \not-powerful-translator\chatgpt_trans.py
Description: 定义 ChatGPT 翻译类，其中根据翻译类型定义了两个翻译方法，分别为中文翻译为英文和英文翻译为中文；并以此定义了两个翻译提示。
同时还安排了两种翻译方式，一种是普通的请求方式，一种是流的方式，流的方式可以实现实时翻译，默认使用此方式。

Copyright (c) 2023 by {brilliantrough pzyinnju@163.com}, All Rights Reserved. 
"""

from urllib.parse import urlsplit, urlunsplit
import json
from .network import NetworkEngine

prompt_zh2en = "You should act as an English translator, spelling corrector and improver. The user will speak to you in any language and you will detect the language, translate it and answer in the corrected and improved version of my text, in English. You should only reply the correction, the improvements and nothing else, do not write explanations. Your goal is to ensure that the translation is as smooth and natural as possible, while not changing the meaning of the text."

prompt_en2zh = "You should act as a Chinese translator, spelling corrector and improver. The user will speak to you in any language and you will detect the language, translate it and answer in the corrected and improved version of my text, in Chinese. You should only reply the correction, the improvements and nothing else, do not write explanations. Your goal is to ensure that the translation is as smooth and natural as possible, while not changing the meaning of the text. For certain electronic information and computer-related terminology, such as Transformer, LLM, and some titles, please do not translate."

prompt_sst = """
You need to translate the English I provide you into Chinese. Note that the English translation I provide you is marked with each block separated by carriage returns. Please translate it for me by block, retaining the detailed structure, that is, retaining the original carriage returns.
In addition, some texts are recognized from screenshots, and there will be some recognition errors. For example, the dots in the screenshots are recognized as e, etc. Please distinguish and translate them properly, and still maintain the same structure.
"""


class ChatGPT(NetworkEngine):
    def __init__(
        self,
        api_base: str = "https://api.openai.com/v1",
        api_key: str = "",
        stream_flag: bool = False,
        model: str = "gpt-4o-mini",
    ):
        super().__init__()
        self.stream_flag = stream_flag
        self.api_key = api_key
        base_url = urlsplit(api_base)
        base_path = base_url.path.rstrip("/")
        self.url = urlunsplit(base_url._replace(path=base_path + "/chat/completions"))
        self.model = model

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
        return self.send("POST", lambda response: response["choices"][0]["message"]["content"],
                         body=json.dumps(data).encode(), headers=headers, stream=stream, attempts=3)

    def chatgpt_zh2en(
        self, text: str, stream: bool = False, sst: bool = False
    ):
        return self.chatgpt(prompt_zh2en, text, stream=stream)

    def chatgpt_en2zh(
        self, text: str, stream: bool = False, sst: bool = False
    ):
        return (
            self.chatgpt(prompt_sst, text)
            if sst
            else self.chatgpt(prompt_en2zh, text, stream=stream)
        )

    def en2zh(self, text: str):
        return self.chatgpt_en2zh(text)

    def zh2en(self, text: str):
        return self.chatgpt_zh2en(text)
