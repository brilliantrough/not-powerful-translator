'''
Author: brilliantrough pzyinnju@163.com
Date: 2023-06-28 22:24:30
LastEditors: brilliantrough pzyinnju@163.com
LastEditTime: 2024-03-08 16:04:08
Description: 定义了 Google 翻译类，其中定义了翻译方法 google，以及设置代理方法 setProxy。

Copyright (c) 2023 by {brilliantrough pzyinnju@163.com}, All Rights Reserved. 
'''

from .network import NetworkEngine


class Google(NetworkEngine):
    def __init__(self):
        super().__init__()
        self.url = "https://translate.googleapis.com/translate_a/single"

    def google(self, text, src="en", dst="zh-CN"):
        def parse(data):
            if not isinstance(data, list) or not data or not isinstance(data[0], list):
                raise ValueError("Google 响应缺少译文")
            if any(not isinstance(item, list) or not item or not isinstance(item[0], str) for item in data[0]):
                raise ValueError("Google 译文格式错误")
            return "".join(item[0] for item in data[0])

        return self.send("GET", parse,
                         params={"client": "gtx", "sl": src, "tl": dst, "dt": "t", "q": text},
                         attempts=3)

    def google_zh2en(self, text: str):
        return self.google(text, src="zh-CN", dst="en")

    def google_en2zh(self, text: str):
        return self.google(text, src="en", dst="zh-CN")
    
    def en2zh(self, text: str):
        return self.google_en2zh(text)

    def zh2en(self, text: str):
        return self.google_zh2en(text)
