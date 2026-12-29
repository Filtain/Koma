"""Round-trip synthetic patches through the signed application and its ICC profiles."""
import io
from pathlib import Path
import sys
import tempfile

import numpy as np
from PIL import Image, ImageCms

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "sdk/python"))
from koma_agent import Koma


def verify(app):
    spaces = {"sRGB": "srgb", "displayP3": "display p3", "adobeRGB": "adobe",
              "proPhotoRGB": "romm", "rec2020": "2020"}
    patches = np.array([[90, 80, 74], [204, 142, 111], [128]*3, [32]*3,
                        [170, 76, 94], [30, 64, 120], [38, 164, 68], [220]*3], dtype=np.uint8)
    pixels = np.tile(np.repeat(patches, 40, axis=0), (160, 1, 1))
    with tempfile.TemporaryDirectory(prefix="koma-color-") as temp:
        src, dst = Path(temp)/"input", Path(temp)/"output"
        src.mkdir()
        dst.mkdir()
        Image.fromarray(pixels).save(src/"patches.png")
        srgb = ImageCms.createProfile("sRGB")
        with Koma(app, src, dst) as client:
            for width in (320, 160):
                for space, name in spaces.items():
                    result = client.call("koma_export", input="patches.png", output=f"{space}-{width}.tif",
                                         edit={}, exportOptions={"colorSpace": space, "keepMetadata": False,
                                                                 "longEdge": width})
                    assert result["colorSpace"] == space and result["bitsPerChannel"] == 16
                    with Image.open(dst/result["output"]) as image:
                        assert image.size == (width, width // 2) and image.tag_v2[258][:3] == (16, 16, 16)
                        profile = ImageCms.getOpenProfile(io.BytesIO(image.info["icc_profile"]))
                        label = ImageCms.getProfileDescription(profile).lower()
                        assert name in label, (space, label)
                        restored = ImageCms.profileToProfile(image, profile, srgb, renderingIntent=1, outputMode="RGB")
                        sampled = np.asarray(restored)[width//4, width//16::width//8, :3]
                        # Pillow reads RGB TIFFs as 8 bits/channel. Account for
                        # quantization both on decode and after ICC conversion.
                        error = np.max(np.abs(sampled.astype(float) - patches))
                        assert error <= 2, (space, width, error)
        print("PASS 16-bit TIFF embedded ICC and pixel round-trip in five spaces, full size and resized")


if __name__ == "__main__":
    verify(Path(sys.argv[1]).resolve())
