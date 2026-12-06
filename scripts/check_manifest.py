"""Verify the checksums of the published files."""
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    manifest = ROOT / "SHA256SUMS"
    paths = set()
    for line in manifest.read_text().splitlines():
        expected, name = line.split("  ", 1)
        relative = Path(name)
        if relative.is_absolute() or ".." in relative.parts or name in paths:
            raise SystemExit(f"Invalid manifest entry: {name}")
        path = ROOT / relative
        if path.is_symlink() or hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise SystemExit(f"SHA-256 mismatch: {name}")
        paths.add(name)
    if not paths:
        raise SystemExit("Empty release manifest")
    print(f"SHA-256 verified for {len(paths)} release files")


if __name__ == "__main__":
    main()
