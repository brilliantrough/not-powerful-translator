r"""
Author: brilliantrough pzyinnju@163.com
Date: 2023-06-28 21:54:34
LastEditors: brilliantrough pzyinnju@163.com
LastEditTime: 2023-07-10 20:13:54
FilePath: \googletranslate\translate_ui\deepL_trans.py
Description: 定义了 DeepL 翻译类，其中定义了翻译方法 deepL，以及设置代理方法 setProxy。

Copyright (c) 2023 by {brilliantrough pzyinnju@163.com}, All Rights Reserved. 
"""

import json
import time
from random import randrange
from .network import NetworkEngine

def calculate_valid_timestamp(timestamp, i_count):
    try:
        return timestamp + (i_count - timestamp % i_count)
    except ZeroDivisionError:
        return timestamp
    
    
def generate_timestamp(sentences):
    now = int(time.time() * 1000)
    i_count = 1
    for sentence in sentences:
        i_count += sentence.count("i")

    return calculate_valid_timestamp(now, i_count)

def generate_id():
    return randrange(1_000_000, 100_000_000)




# BUG: 这里存在一些问题，通过模拟浏览器请求有时无法成功，甚至可能会导致自己当前的浏览器无法访问 deepL 网站
# NOTE: 这里会使用到 deepL 的 jsonrpc 接口，但是这个接口是通过浏览器访问的，所以需要模拟浏览器请求。同时也会消耗 DeepL 的免费额度。
class DeepL(NetworkEngine):
    def __init__(self):
        super().__init__()
        self.url = "https://www2.deepl.com/jsonrpc"

    def deepL(self, text: str, src: str = "ZH", dst: str = "EN"):
        """使用 deepL 翻译文本

        Args:
            text (str): 待翻译的文本
            src (str, optional): 待翻译文本语言，默认为 'ZH'
            dst (str, optional): 目标语言，默认为 'EN'

        Returns:
            TranslationRequest: 通过 text 和 finished 信号返回结果的异步请求。
        """
        headers = {
            "Content-Type": "application/json",
            "User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/114.0.0.0 Safari/537.36 Edg/114.0.1823.58",
            "Referer": "https://www.deepl.com/translator",
        }

        data = {
            "jsonrpc": "2.0",
            "method": "LMT_handle_jobs",
            "params": {
                "jobs": [
                    {
                        "kind": "default",
                        "raw_en_sentence": text,
                        "raw_en_context_before": [],
                        "raw_en_context_after": [],
                        "quality": "fast",
                    }
                ],
                "lang": {
                    "user_preferred_langs": ["EN", "ZH"],
                    "source_lang_user_selected": src,
                    "target_lang": dst,
                },
                "priority": 1,
                "commonJobParams": {},
                "timestamp": generate_timestamp(text),
            },
            "id": generate_id(),
        }

        return self.send("POST", lambda response: response["result"]["translations"][0]["beams"][0]["postprocessed_sentence"],
                         body=json.dumps(data).encode(), headers=headers, attempts=3)

    def deepL_zh2en(self, text: str):
        """调用 deepL 将中文翻译为英文

        Args:
            text (str): 待翻译的文本

        Returns:
            TranslationRequest: 异步翻译请求。
        """
        return self.deepL(text, "ZH", "EN")

    def deepL_en2zh(self, text: str):
        """调用 deepL 将英文翻译为中文

        Args:
            text (str): 待翻译的文本

        Returns:
            TranslationRequest: 异步翻译请求。
        """
        return self.deepL(text, "EN", "ZH")

    def en2zh(self, text: str):
        return self.deepL_en2zh(text)

    def zh2en(self, text: str):
        return self.deepL_zh2en(text)
