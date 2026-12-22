import io
import sys
import re
import os
import tempfile

from pathlib import Path
from PIL import Image, ImageOps, ImageChops


# =========================================
# OFFLINE AI BACKGROUND REMOVAL
# =========================================

def cut(img):

    import numpy as np
    import onnxruntime as ort

    model = (
        Path(__file__).resolve().parents[1]
        / ".media/u2net.onnx"
    )

    if not model.exists():
        raise ValueError("AI model missing")

    print("Loading offline AI model...")
    print("Original resolution:", img.size)

    cfg = ort.SessionOptions()

    cfg.intra_op_num_threads = 4

    session = ort.InferenceSession(
        str(model),
        cfg,
        providers=["CPUExecutionProvider"]
    )

    print("Detecting foreground...")

    # Resize a temporary copy for AI inference

    x = np.asarray(
        img.convert("RGB").resize(
            (320, 320),
            Image.Resampling.LANCZOS
        ),
        dtype=np.float32
    )

    x = x / max(float(x.max()), 1)

    # Normalize model input

    x = (
        (x - [.485, .456, .406])
        / [.229, .224, .225]
    ).astype("float32")

    tensor = x.transpose(2, 0, 1)[None]

    input_name = session.get_inputs()[0].name
    output_name = session.get_outputs()[0].name

    y = session.run(
        [output_name],
        {input_name: tensor}
    )[0].squeeze()

    if (
        not np.isfinite(y).all()
        or np.ptp(y) < 1e-6
    ):
        raise ValueError("No clear subject detected")

    # Generate transparency mask

    mask = Image.fromarray(
        (
            (y - y.min()) * 255 / np.ptp(y)
        ).clip(0, 255).astype("uint8")
    )

    # Restore mask to original resolution

    mask = mask.resize(
        img.size,
        Image.Resampling.LANCZOS
    )

    # Preserve original RGB values

    img.putalpha(
        ImageChops.multiply(
            img.getchannel("A"),
            mask
        )
    )

    print("Output resolution:", img.size)
    print("Background removal completed.")

    return img


# =========================================
# TARGET-SIZE COMPRESSION
# =========================================

def compress(src, limit, pdf):

    if src.stat().st_size <= limit:
        raise ValueError(
            "Already within target. Original unchanged."
        )

    if pdf:

        import pypdfium2 as pdfium

        doc = pdfium.PdfDocument(str(src))

        if not 1 <= len(doc) <= 30:
            raise ValueError(
                "Use a scanned PDF of 1-30 pages"
            )

        print("PDF pages:", len(doc))

    else:

        with Image.open(src) as im:

            if im.format != "JPEG":
                raise ValueError(
                    "Use a JPEG image or scanned PDF"
                )

            photo = ImageOps.exif_transpose(
                im
            ).convert("RGB")

    # Try full resolution first

    for scale in [
        1, .85, .7, .55, .4, .3, .2
    ]:

        if pdf:

            dpi = round(160 * scale)

            if dpi < 70:
                break

            pixels = sum(
                w * h
                for w, h in map(
                    doc.get_page_size,
                    range(len(doc))
                )
            ) * (dpi / 72) ** 2

            if pixels > 40000000:
                continue

            pages = [
                p.render(
                    scale=dpi / 72
                ).to_pil().convert("RGB")
                for p in doc
            ]

            opts = dict(
                save_all=True,
                append_images=pages[1:],
                resolution=dpi
            )

        else:

            size = tuple(
                max(1, round(v * scale))
                for v in photo.size
            )

            pages = [
                photo.resize(
                    size,
                    Image.Resampling.LANCZOS
                )
            ]

            opts = {
                "optimize": True
            }

        # Binary search for suitable quality

        lo = 35
        hi = 95
        best = None

        while lo <= hi:

            q = (lo + hi) // 2

            buf = io.BytesIO()

            pages[0].save(
                buf,
                "PDF" if pdf else "JPEG",
                quality=q,
                **opts
            )

            if buf.tell() <= limit:

                best = buf.getvalue()

                lo = q + 1

            else:

                hi = q - 1

        if best:

            print("Compression completed.")

            return best

    raise ValueError(
        "Target too small or document too large. "
        "Try a larger target or fewer pages."
    )


# =========================================
# COMMAND HANDLER
# =========================================

def main():

    args = sys.argv[1:]

    if len(args) == 2 and args[0] == "remove-bg":

        src = Path(args[1])

        with Image.open(src) as im:

            if (
                im.format not in ("JPEG", "PNG", "WEBP")
                or im.mode not in ("RGB", "RGBA")
                or getattr(im, "is_animated", False)
            ):
                raise ValueError(
                    "Use a single RGB/RGBA JPEG, PNG or WebP"
                )

            img = ImageOps.exif_transpose(
                im
            ).convert("RGBA")

        buf = io.BytesIO()

        cut(img).save(
            buf,
            "PNG",
            icc_profile=img.info.get("icc_profile")
        )

        data = buf.getvalue()

        dest = src.with_name(
            src.stem + "-cutout.png"
        )

    elif len(args) == 3 and args[0] == "compress":

        src = Path(args[1])

        match = re.fullmatch(
            r"([1-9][0-9]*)(KB|MB)",
            args[2].upper()
        )

        if not match:
            raise ValueError(
                "Example target: 200KB or 1MB"
            )

        limit = int(match[1]) * (
            1000 if match[2] == "KB"
            else 1000000
        )

        pdf = src.suffix.lower() == ".pdf"

        print("Original size:", src.stat().st_size)
        print("Target size:", limit)

        data = compress(src, limit, pdf)

        dest = src.with_name(
            src.stem + "-compressed"
            + (".pdf" if pdf else ".jpg")
        )

    else:

        raise ValueError(
            "Use remove-bg PHOTO or compress FILE TARGET"
        )

    # Safely save without overwriting existing files

    with tempfile.NamedTemporaryFile(
        dir=dest.parent
    ) as f:

        f.write(data)
        f.flush()

        os.link(f.name, dest)

    print()
    print("====================================")
    print("       PROCESSING COMPLETED")
    print("====================================")
    print("Saved:", dest)
    print("Output size:", len(data), "bytes")

    if args[0] == "compress":

        original = src.stat().st_size

        savings = (
            1 - len(data) / original
        ) * 100

        print(f"Space saved: {savings:.2f}%")

    print("====================================")


try:
    main()

except FileExistsError:

    sys.exit(
        "Output already exists. Rename it before retrying."
    )

except Exception as e:

    sys.exit("ByteFetch media error: " + str(e))
