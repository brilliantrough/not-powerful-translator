import pytesseract
from PIL import Image, ImageDraw, ImageFont
from app.runtime_state import FONT_SST
from pathlib import Path
from PySide6.QtCore import QPointF, QSize
from PySide6.QtGui import QPolygonF
from .backends import OcrBlock, OcrResult, OcrWord


def get_font_color(bg_color):
    """Determine font color based on background color for best visibility."""
    # Normalize RGB values to [0, 1]
    r, g, b = [x / 255.0 for x in bg_color]
    # Calculate luminance
    luminance = 0.299 * r + 0.587 * g + 0.114 * b
    # Return black or white font color based on luminance
    return "black" if luminance > 0.5 else "white"


def return_wrapped_text(draw, text, font, width, num):
    i = num
    j = 0
    wrapped_text = ""
    if "\n" in text:
        text = text.split("\n")
    else:
        text = [text]
    for line in text:
        while True:
            if i >= len(line):
                wrapped_text += line[j:i]
                break
            # Split the text into lines and measure each line separately
            length = draw.textlength(line[j:i], font=font)
            if length > width:
                wrapped_text += line[j : i - 2] + "\n"
                j = i - 2
            i += 2
        wrapped_text += "\n"
        i = num
        j = 0
    return wrapped_text


def recognize_tesseract(image_name):
    with Image.open(image_name) as image:
        data = pytesseract.image_to_data(image, output_type=pytesseract.Output.DICT, timeout=30)
        image_size = QSize(*image.size)
    blocks = {}
    for i, text in enumerate(data["text"]):
        if not text.strip():
            continue
        left, top = data["left"][i], data["top"][i]
        right, bottom = left + data["width"][i], top + data["height"][i]
        confidence = float(data["conf"][i])
        word = OcrWord(text, QPolygonF([
            QPointF(left, top), QPointF(right, top),
            QPointF(right, bottom), QPointF(left, bottom),
        ]), confidence / 100 if confidence >= 0 else None, data["par_num"][i], data["line_num"][i])
        blocks.setdefault((data["page_num"][i], data["block_num"][i]), []).append(word)
    return OcrResult(image_size, [
        OcrBlock(" ".join(word.text for word in words), words) for words in blocks.values()
    ])


def render_translation(image_name, result, text_trans, output_dir):
    image = Image.open(image_name)
    draw = ImageDraw.Draw(image)
    # 指定矩形的颜色
    rectangle_color = (255, 255, 255)  # 白色
    i = 0
    for block in result.blocks:
        boxes = [word.polygon.boundingRect() for word in block.words]
        left = int(min(box.left() for box in boxes))
        right = int(max(box.right() for box in boxes))
        height = int(max(box.height() for box in boxes))
        top = int(min(box.top() for box in boxes))
        bottom = int(max(box.bottom() for box in boxes))

        rectangle_color = image.getpixel((max(0, left - 2), max(0, top - 2)))

        # 在图像上绘制矩形
        draw.rectangle([(left, top), (right, bottom)], fill=rectangle_color)

        # 选择要绘制的文本和文本颜色
        text = text_trans[i]
        i += 1
        box_height = bottom - top if bottom - top > height else height
        if len(text) == 0:
            continue

        pix = int((((right - left) * box_height / len(text)) ** 0.5) * 0.9)

        # 选择一个字体和字号，确保字体包含中文字符
        font = ImageFont.truetype(FONT_SST, size=pix)
        wrapped_text = return_wrapped_text(
            draw, text, font, (right - left) * 0.9, int((right - left) / pix) + 1
        )
        # text_color = (0, 0, 0)  # 黑色
        text_color = get_font_color(rectangle_color[:3])

        # 指定文本的位置
        text_position = (left, top)

        # 在图像上绘制文本
        draw.text(text_position, wrapped_text, fill=text_color, font=font)

        # 保存图像或显示图像
    image.save(Path(output_dir) / "screenshot_text.png")
    original, translated = "\n".join(block.text for block in result.blocks), "\n".join(text_trans)
    return original, translated
