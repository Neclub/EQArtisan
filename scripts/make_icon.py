"""Turn the generated magenta-background icon into a transparent PNG + ICO.

Run:  py scripts/make_icon.py <source_image> <output_folder>
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image


def main(src: str, out_dir: str) -> None:
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)

    img = Image.open(src).convert("RGB")
    px = np.asarray(img).astype(np.float32)

    # Background colour = median of the border pixels.
    border = np.concatenate([px[0], px[-1], px[:, 0], px[:, -1]])
    bg = np.median(border, axis=0)

    # Alpha from colour distance to the background (soft edge).
    dist = np.linalg.norm(px - bg, axis=2)
    alpha = np.clip((dist - 45.0) / (120.0 - 45.0), 0.0, 1.0)

    # Remove the background colour bleeding into semi-transparent edges.
    a = np.maximum(alpha, 1e-3)[..., None]
    color = (px - (1.0 - a) * bg) / a
    color = np.clip(color, 0, 255)

    rgba = np.dstack([color, alpha * 255.0]).astype(np.uint8)
    result = Image.fromarray(rgba, "RGBA")

    # Crop to content with a little padding, then make it square.
    bbox = result.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox()
    result = result.crop(bbox)
    side = int(max(result.size) * 1.08)
    canvas = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    canvas.paste(result, ((side - result.width) // 2, (side - result.height) // 2))
    canvas = canvas.resize((1024, 1024), Image.LANCZOS)

    canvas.save(out / "icon.png")
    canvas.save(
        out / "icon.ico",
        sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)],
    )
    print("Saved", out / "icon.png", "and", out / "icon.ico")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
