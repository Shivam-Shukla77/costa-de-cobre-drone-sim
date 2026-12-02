"""Download CC0 Poly Haven 1k GLTF models and PBR ground textures for the quadcopter arena."""

import json
import os
import urllib.request

BASE_DIR = r"D:\3d moddeling\assets"
PROPS_DIR = os.path.join(BASE_DIR, "props")
TEX_DIR = os.path.join(BASE_DIR, "textures")

MODELS_TO_FETCH = [
    "Barrel_01",
    "concrete_road_barrier",
    "ammo_box",
    "boulder_01",
]

TEXTURES_TO_FETCH = [
    "asphalt_track",
]


def fetch_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": "quad-game-assets/1.0"})
    with urllib.request.urlopen(req, timeout=30) as r:
        return json.loads(r.read().decode("utf-8"))


def download_file(url, dst_path):
    os.makedirs(os.path.dirname(dst_path), exist_ok=True)
    if os.path.exists(dst_path) and os.path.getsize(dst_path) > 0:
        return False
    req = urllib.request.Request(url, headers={"User-Agent": "quad-game-assets/1.0"})
    with urllib.request.urlopen(req, timeout=60) as r:
        data = r.read()
    with open(dst_path, "wb") as f:
        f.write(data)
    return True


def fetch_model(asset_id):
    files = fetch_json(f"https://api.polyhaven.com/files/{asset_id}")
    gltf_entry = files.get("gltf", {}).get("1k", {}).get("gltf", {})
    if not gltf_entry:
        raise RuntimeError(f"No 1k gltf for {asset_id}")

    out_dir = os.path.join(PROPS_DIR, asset_id)
    os.makedirs(out_dir, exist_ok=True)

    main_url = gltf_entry["url"]
    main_name = os.path.basename(main_url)
    download_file(main_url, os.path.join(out_dir, main_name))

    includes = gltf_entry.get("include", {})
    for rel_path, info in includes.items():
        download_file(info["url"], os.path.join(out_dir, rel_path))

    print(f"MODEL_OK: {asset_id} -> {os.path.join(out_dir, main_name)} ({len(includes) + 1} files)")


def fetch_texture(tex_id):
    files = fetch_json(f"https://api.polyhaven.com/files/{tex_id}")
    out_dir = os.path.join(TEX_DIR, tex_id)
    os.makedirs(out_dir, exist_ok=True)

    fetched = []
    for map_name in ("Diffuse", "arm", "nor_gl", "Rough"):
        map_dict = files.get(map_name, {}).get("1k", {})
        fmt_entry = map_dict.get("jpg") or map_dict.get("png")
        if not fmt_entry:
            continue
        url = fmt_entry["url"]
        ext = os.path.splitext(url)[1]
        dst = os.path.join(out_dir, f"{tex_id}_{map_name}{ext}")
        download_file(url, dst)
        fetched.append(os.path.basename(dst))

    print(f"TEXTURE_OK: {tex_id} -> {out_dir} ({', '.join(fetched)})")


def main():
    for m in MODELS_TO_FETCH:
        fetch_model(m)
    for t in TEXTURES_TO_FETCH:
        fetch_texture(t)
    print("ALL_DOWNLOADS_COMPLETE")


if __name__ == "__main__":
    main()
