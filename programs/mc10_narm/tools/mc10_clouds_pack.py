"""environment/clouds.png as one bit a cell (its pixels are cloud or not):
MC10/clouds.mc10, 256 rows of 32 bytes, for mc10_clouds.tc.

    python tools/mc10_clouds_pack.py [--jar 1.0.jar]
"""
import argparse, io, os, zipfile
from pathlib import Path
import numpy as np
from PIL import Image
p = argparse.ArgumentParser(); p.add_argument('--jar', default=Path(os.environ.get('APPDATA', '')) / '.minecraft/versions/1.0/1.0.jar'); a = p.parse_args()
with zipfile.ZipFile(a.jar) as z: image = np.asarray(Image.open(io.BytesIO(z.read('environment/clouds.png'))).convert('RGBA'))
cloud = image[..., 3] > 25  # EntityRenderer's alpha test, 0.1
assert image.shape == (256, 256, 4) and (image[cloud] == 255).all()
out = Path(__file__).resolve().parents[1] / 'MC10/clouds.mc10'; out.write_bytes(np.packbits(cloud, axis=1, bitorder='little').tobytes())
print(out.name, out.stat().st_size, 'bytes,', f'{cloud.mean():.0%} cloud')
