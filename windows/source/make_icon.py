from PIL import Image, ImageDraw

S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)

# Rounded square with a blue vertical gradient.
radius = 220
top = (0, 120, 212)
bottom = (0, 78, 168)
grad = Image.new("RGBA", (S, S))
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    color = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    gd.line([(0, y), (S, y)], fill=color)
mask = Image.new("L", (S, S), 0)
md = ImageDraw.Draw(mask)
md.rounded_rectangle([40, 40, S - 40, S - 40], radius=radius, fill=255)
img.alpha_composite(Image.composite(grad, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask))

# Bluetooth rune.
pen = 72
cx = S // 2
top_y = 250
bot_y = 774
mid_y = S // 2
right_x = 716
left_x = 308
points = [
    (cx, top_y), (right_x, 392), (left_x, 632),
    (cx, bot_y), (right_x, 632), (left_x, 392)
]
# Draw each segment with round caps.
for a, b in [((cx, top_y), (right_x, 392)), ((right_x, 392), (left_x, 632)),
             ((left_x, 632), (cx, bot_y)), ((cx, bot_y), (right_x, 632)),
             ((right_x, 632), (left_x, 392)), ((cx, top_y), (cx, bot_y))]:
    d.line([a, b], fill=(255, 255, 255, 255), width=pen, joint="curve")
for p in [(cx, top_y), (right_x, 392), (left_x, 632), (cx, bot_y), (right_x, 632), (left_x, 392)]:
    d.ellipse([p[0]-pen//2, p[1]-pen//2, p[0]+pen//2, p[1]+pen//2], fill=(255, 255, 255, 255))

img.save("app.ico", format="ICO", sizes=[(16,16),(20,20),(24,24),(32,32),(40,40),(48,48),(64,64),(128,128),(256,256)])
img.resize((256, 256), Image.LANCZOS).save("app-icon-preview.png")
print("ok")
