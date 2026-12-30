"""Cross-check pvr_image.h's PCX output against a completely independent decoder.

PIL's PCX reader was written by other people to a specification document, so if it agrees with the
frames pyre_run wrote, the encoder is correct and not merely self-consistent. The reference is the
BMP the same run produced from the same pixels.
"""
import subprocess
import sys

from PIL import Image

def diff(a, b):
    if a.size != b.size:
        return f"size {a.size} vs {b.size}"
    pa, pb = a.getdata(), b.getdata()
    n = a.size[0] * a.size[1]
    bad = 0
    first = None
    for i, (x, y) in enumerate(zip(pa, pb)):
        if x != y:
            bad += 1
            if first is None:
                first = (i % a.size[0], i // a.size[0], x, y)
    return f"{bad} of {n} differ, first {first}" if bad else f"identical across all {n} pixels"

for src, ref in [("scratch/town_0.pcx", "scratch/town_0.bmp"),
                 ("scratch/a.pcx", "scratch/a.bmp")]:
    pcx = Image.open(src)
    bmp = Image.open(ref)
    print(f"{src}: mode={pcx.mode} size={pcx.size} info={pcx.info.get('version')}", file=sys.stderr)
    print(f"  vs {ref}: {diff(pcx.convert('RGB'), bmp.convert('RGB'))}")

# The other direction: PIL writes a PCX, and pvr_image.h has to read it. This one uses the flat
# image, because PIL quantises to its own palette and only flat art survives that unchanged.
Image.open("scratch/a.bmp").convert("P", palette=Image.Palette.WEB).save("scratch/pil.pcx")
print("now run:  ./bin/pcxtool.exe --compare scratch/pil.pcx scratch/a.bmp")
