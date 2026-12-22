import sys
import subprocess
import tempfile

from pathlib import Path
from PIL import Image, ImageDraw

import pypdfium2 as pdf

exe = str(Path(sys.argv[1]).resolve())

with tempfile.TemporaryDirectory() as d:

    def run(*args):

        subprocess.run(
            [exe, *args],
            cwd=d,
            check=True
        )

    p = Path(d)

    # Generate image for background removal

    im = Image.new(
        "RGB",
        (720, 480),
        "white"
    )

    ImageDraw.Draw(im).ellipse(
        (200, 60, 520, 420),
        fill="red"
    )

    im.save(p / "demo.png")

    run("remove-bg", "demo.png")

    out = Image.open(
        p / "demo-cutout.png"
    )

    assert out.size == im.size

    print("PASS: Original image dimensions")

    assert (
        out.convert("RGB").tobytes()
        == im.tobytes()
    )

    print("PASS: Original RGB pixel preservation")

    assert (
        out.getpixel((360, 240))[3]
        > out.getpixel((0, 0))[3] + 100
    )

    print("PASS: Foreground detection")

    # Generate compression test data

    im = Image.effect_noise(
        (900, 900), 60
    ).convert("RGB")

    im.save(
        p / "x.jpg",
        quality=98
    )

    im.save(
        p / "x.pdf",
        save_all=True,
        append_images=[im],
        quality=98
    )

    run("compress", "x.jpg", "200KB")

    run("compress", "x.pdf", "800KB")

    assert (
        p / "x-compressed.jpg"
    ).stat().st_size <= 200000

    print("PASS: JPEG target-size compression")

    assert (
        p / "x-compressed.pdf"
    ).stat().st_size <= 800000

    assert len(
        pdf.PdfDocument(
            str(p / "x-compressed.pdf")
        )
    ) == 2

    print("PASS: PDF target-size compression")
    print("PASS: PDF page count preservation")
