"""The Java 8 class library for Linux, unpacked from Azul's Zulu into build/library. It is never downloaded by itself.

python tools/library.py     unpacks it, if that has not been done
"""
import hashlib
import sys
import tarfile
from pathlib import Path

FOLDER = Path(__file__).resolve().parents[1] / "build/library"
NAME = "zulu8.96.0.205-ca-jre8.0.504-linux_x64"
ARCHIVE = FOLDER / f"{NAME}.tar.gz"
SHA256 = "f443c5f525d1fd6a1e51739f7ae589e8a8e142e8cdc5674375261f8889449db4"     # from Azul's metadata service, 2026-12-27
HOME = FOLDER / "jre"
LIB = HOME / "lib"
# Which jars the VM searches for the library's classes, in this order.
JARS = ["rt.jar", "jsse.jar", "jce.jar", "charsets.jar", "resources.jar", "ext/localedata.jar", "ext/sunjce_provider.jar", "ext/zipfs.jar"]


class LibraryError(RuntimeError):
    pass


def ensure():
    done = FOLDER / "unpacked.txt"
    if done.exists() and done.read_text() == SHA256:
        return
    if not ARCHIVE.exists():
        raise LibraryError(f"The Java class library is missing. Fetch https://cdn.azul.com/zulu/bin/{ARCHIVE.name} (42 MB) and put it into {FOLDER}")
    if hashlib.sha256(ARCHIVE.read_bytes()).hexdigest() != SHA256:
        raise LibraryError(f"{ARCHIVE} is not the file it should be: its SHA-256 is wrong")
    with tarfile.open(ARCHIVE) as tar:
        for member in tar:
            top, _, rest = member.name.partition("/")
            if rest.startswith("lib/") and member.isfile() and not rest.endswith(".so"):
                member.name = rest
                tar.extract(member, HOME, filter="data")
    done.write_text(SHA256)


if __name__ == "__main__":
    try:
        ensure()
        print(HOME)
    except LibraryError as error:
        sys.exit(str(error))
