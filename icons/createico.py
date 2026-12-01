from pathlib import Path

from PIL import Image

icon_dir = Path(__file__).resolve().parent
input_file = icon_dir / "komapedit_logo.png"
output_file = icon_dir / "komapedit_logo.ico"

sizes = [
    (16, 16),
    (24, 24),
    (32, 32),
    (48, 48),
    (64, 64),
    (128, 128),
    (256, 256),
]

img = Image.open(input_file).convert("RGBA")
img.save(output_file, format="ICO", sizes=sizes)

print("ICO file created:", output_file)
