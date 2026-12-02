"""Download real Las Negras elevation DEM, CC0 coastal Poly Haven models/textures, and OFL fonts."""

import json
import math
import os
import struct
import urllib.request
import zlib

ROOT_DIR = r"D:\3d moddeling\assets"
TERRAIN_DIR = os.path.join(ROOT_DIR, "terrain")
PROPS_DIR = os.path.join(ROOT_DIR, "props")
TEX_DIR = os.path.join(ROOT_DIR, "textures")
FONTS_DIR = os.path.join(ROOT_DIR, "fonts")

for d in (TERRAIN_DIR, PROPS_DIR, TEX_DIR, FONTS_DIR):
    os.makedirs(d, exist_ok=True)


import time

def download_bytes(url, retries=4):
    last_err = None
    for attempt in range(retries):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "costa-de-cobre-builder/1.0"})
            with urllib.request.urlopen(req, timeout=45) as r:
                return r.read()
        except Exception as exc:
            last_err = exc
            time.sleep(1.0 + attempt * 1.5)
    raise last_err


def download_file(url, dst_path):
    os.makedirs(os.path.dirname(dst_path), exist_ok=True)
    if os.path.exists(dst_path) and os.path.getsize(dst_path) > 0:
        return False
    data = download_bytes(url)
    with open(dst_path, "wb") as f:
        f.write(data)
    return True


def decode_png_rgb(png_bytes):
    """Minimal pure-stdlib PNG decoder supporting 8-bit RGB/RGBA PNGs (for Mapzen Terrarium DEM)."""
    if png_bytes[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("Not a PNG file")
    pos = 8
    width = height = bit_depth = color_type = 0
    idat_chunks = []
    while pos < len(png_bytes):
        length, ctype = struct.unpack(">I4s", png_bytes[pos : pos + 8])
        pos += 8
        cdata = png_bytes[pos : pos + length]
        pos += length + 4
        if ctype == b"IHDR":
            width, height, bit_depth, color_type, comp, flt, interlace = struct.unpack(">IIBBBBB", cdata)
            if bit_depth != 8 or interlace != 0 or color_type not in (2, 6):
                raise ValueError(f"Unsupported PNG format: depth={bit_depth} type={color_type} interlace={interlace}")
        elif ctype == b"IDAT":
            idat_chunks.append(cdata)
        elif ctype == b"IEND":
            break

    raw = zlib.decompress(b"".join(idat_chunks))
    bpp = 3 if color_type == 2 else 4
    stride = width * bpp
    recon = bytearray(height * stride)

    def paeth(a, b, c):
        p = a + b - c
        pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
        if pa <= pb and pa <= pc:
            return a
        return b if pb <= pc else c

    in_pos = 0
    for y in range(height):
        ftype = raw[in_pos]
        in_pos += 1
        row_start = y * stride
        prev_start = (y - 1) * stride
        for i in range(stride):
            x = raw[in_pos + i]
            a = recon[row_start + i - bpp] if i >= bpp else 0
            b = recon[prev_start + i] if y > 0 else 0
            c = recon[prev_start + i - bpp] if (y > 0 and i >= bpp) else 0
            if ftype == 0:
                v = x
            elif ftype == 1:
                v = (x + a) & 0xFF
            elif ftype == 2:
                v = (x + b) & 0xFF
            elif ftype == 3:
                v = (x + ((a + b) >> 1)) & 0xFF
            elif ftype == 4:
                v = (x + paeth(a, b, c)) & 0xFF
            else:
                raise ValueError(f"Bad PNG filter {ftype}")
            recon[row_start + i] = v
        in_pos += stride
    return width, height, bpp, recon


def build_las_negras_dem():
    """Fetch real AWS Mapzen Terrarium elevation tile for Las Negras (36.8783N, -2.0044W)."""
    lat, lon = 36.8783, -2.0044
    z = 13
    n = 2 ** z
    xtile_f = (lon + 180.0) / 360.0 * n
    ytile_f = (1.0 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2.0 * n
    xtile, ytile = int(xtile_f), int(ytile_f)
    frac_x, frac_y = xtile_f - xtile, ytile_f - ytile

    tile_url = f"https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{xtile}/{ytile}.png"
    png_path = os.path.join(TERRAIN_DIR, "las_negras_terrarium.png")
    download_file(tile_url, png_path)
    with open(png_path, "rb") as f:
        w, h, bpp, pixels = decode_png_rgb(f.read())

    # Decode Terrarium elevation: (R*256 + G + B/256) - 32768
    elev = [0.0] * (w * h)
    for idx in range(w * h):
        p = idx * bpp
        r, g, b = pixels[p], pixels[p + 1], pixels[p + 2]
        elev[idx] = (r * 256.0 + g + b / 256.0) - 32768.0

    # Sample a 257x257 grid centered near Las Negras village & coastal cove (~1.2km x 1.2km)
    out_n = 257
    cell_m = 5.0  # 256 * 5m = 1280m core DEM footprint
    # At zoom 13 & lat 36.88N, 1 tile (256 px) is ~3910m -> ~15.27m per pixel
    meters_per_px = (40075016.686 * math.cos(math.radians(lat))) / (n * w)
    cx_px = frac_x * w
    cy_px = frac_y * h

    dem_bin_path = os.path.join(TERRAIN_DIR, "las_negras_dem.bin")
    heights = []
    min_h, max_h = float("inf"), float("-inf")
    for gy in range(out_n):
        wy = (gy - out_n // 2) * cell_m
        py = max(0.0, min(h - 1.001, cy_px + wy / meters_per_px))
        y0 = int(py)
        ty = py - y0
        for gx in range(out_n):
            wx = (gx - out_n // 2) * cell_m
            px = max(0.0, min(w - 1.001, cx_px + wx / meters_per_px))
            x0 = int(px)
            tx = px - x0

            h00 = elev[y0 * w + x0]
            h10 = elev[y0 * w + x0 + 1]
            h01 = elev[(y0 + 1) * w + x0]
            h11 = elev[(y0 + 1) * w + x0 + 1]
            val = (h00 * (1 - tx) + h10 * tx) * (1 - ty) + (h01 * (1 - tx) + h11 * tx) * ty

            # Scale real Mediterranean coastal elevation slightly so cliffs are dramatic yet flyable (0..65m)
            scaled = max(-2.5, val * 0.42)
            heights.append(scaled)
            min_h = min(min_h, scaled)
            max_h = max(max_h, scaled)

    with open(dem_bin_path, "wb") as f:
        f.write(struct.pack("<IIf", out_n, out_n, cell_m))
        f.write(struct.pack(f"<{len(heights)}f", *heights))

    print(f"DEM_OK: {dem_bin_path} ({os.path.getsize(dem_bin_path)} bytes) grid={out_n}x{out_n} min={min_h:.2f}m max={max_h:.2f}m")


def fetch_polyhaven_model(asset_id):
    files = json.loads(download_bytes(f"https://api.polyhaven.com/files/{asset_id}").decode("utf-8"))
    gltf_entry = files.get("gltf", {}).get("1k", {}).get("gltf", {})
    if not gltf_entry:
        raise RuntimeError(f"No 1k gltf for {asset_id}")
    out_dir = os.path.join(PROPS_DIR, asset_id)
    main_url = gltf_entry["url"]
    download_file(main_url, os.path.join(out_dir, os.path.basename(main_url)))
    includes = gltf_entry.get("include", {})
    for rel_path, info in includes.items():
        download_file(info["url"], os.path.join(out_dir, rel_path))
    print(f"PH_MODEL_OK: {asset_id} ({len(includes) + 1} files)")


def fetch_polyhaven_texture(tex_id):
    files = json.loads(download_bytes(f"https://api.polyhaven.com/files/{tex_id}").decode("utf-8"))
    out_dir = os.path.join(TEX_DIR, tex_id)
    fetched = []
    for map_name in ("Diffuse", "arm", "nor_gl"):
        map_dict = files.get(map_name, {}).get("1k", {})
        fmt_entry = map_dict.get("jpg") or map_dict.get("png")
        if not fmt_entry:
            continue
        url = fmt_entry["url"]
        ext = os.path.splitext(url)[1]
        dst = os.path.join(out_dir, f"{tex_id}_{map_name}{ext}")
        download_file(url, dst)
        fetched.append(os.path.basename(dst))
    print(f"PH_TEX_OK: {tex_id} ({', '.join(fetched)})")


def fetch_fonts():
    fonts = [
        ("space_grotesk_bold.ttf", [
            "https://github.com/google/fonts/raw/main/ofl/spacegrotesk/static/SpaceGrotesk-Bold.ttf",
            "https://github.com/google/fonts/raw/main/ofl/chakrapetch/ChakraPetch-Bold.ttf",
        ]),
        ("jetbrains_mono_med.ttf", [
            "https://github.com/google/fonts/raw/main/ofl/jetbrainsmono/fonts/ttf/JetBrainsMono-Medium.ttf",
            "https://github.com/google/fonts/raw/main/ofl/jetbrainsmono/static/JetBrainsMono-Medium.ttf",
            "https://github.com/google/fonts/raw/main/ofl/ibmplexmono/IBMPlexMono-Medium.ttf",
        ]),
    ]
    for fname, urls in fonts:
        dst = os.path.join(FONTS_DIR, fname)
        if os.path.exists(dst) and os.path.getsize(dst) > 0:
            print(f"FONT_CACHED: {dst} ({os.path.getsize(dst)} bytes)")
            continue
        for url in urls:
            try:
                data = download_bytes(url, retries=2)
                with open(dst, "wb") as f:
                    f.write(data)
                print(f"FONT_OK: {dst} ({os.path.getsize(dst)} bytes) from {url}")
                break
            except Exception as e:
                print(f"FONT_TRY_FAIL: {url} -> {e}")


def main():
    build_las_negras_dem()
    for mid in ("coastal_cliff_01", "coast_land_rocks_02", "coast_rocks_01", "island_tree_01", "fir_tree_01"):
        fetch_polyhaven_model(mid)
    fetch_polyhaven_texture("coast_sand_rocks_02")
    fetch_fonts()
    print("LAS_NEGRAS_ASSETS_COMPLETE")


if __name__ == "__main__":
    main()
