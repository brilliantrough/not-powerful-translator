import random
from hashlib import md5
from .network import NetworkEngine


class Baidu(NetworkEngine):
    def __init__(self, appid, appkey):
        super().__init__()
        self.appid = appid
        self.appkey = appkey
        endpoint = "https://api.fanyi.baidu.com"
        path = "/api/trans/vip/translate"
        self.url = endpoint + path

    def _make_md5(self, s, encoding="utf-8"):
        return md5(s.encode(encoding)).hexdigest()

    def translate(self, text, fromLang="auto", toLang="zh"):
        query = text
        salt = random.randint(32768, 65536)
        sign = self._make_md5(self.appid + query + str(salt) + self.appkey)

        headers = {"Content-Type": "application/x-www-form-urlencoded"}
        payload = {
            "appid": self.appid,
            "q": query,
            "from": fromLang,
            "to": toLang,
            "salt": salt,
            "sign": sign,
        }

        def parse(data):
            if "error_code" in data:
                raise ValueError(data["error_msg"])
            return "\n".join(item["dst"] for item in data["trans_result"])

        return self.send("POST", parse, params=payload, headers=headers)

    def baidu_zh2en(self, text: str):
        return self.translate(text, "zh", "en")

    def baidu_en2zh(self, text: str):
        return self.translate(text, "en", "zh")

    def en2zh(self, text: str):
        return self.baidu_en2zh(text)

    def zh2en(self, text: str):
        return self.baidu_zh2en(text)
