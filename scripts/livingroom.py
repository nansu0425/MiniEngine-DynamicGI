"""living_room_core.gltf 를 ModelViewer 가 읽을 수 있게 바꾼다.

1. bufferView 에 든 image 를 파일로 꺼내 uri 로 가리킨다.
2. alphaMode 가 BLEND 인 material 을 쓰는 primitive 를 뺀다. primitive 가 없는 mesh 와 그 mesh 를 가리키는 node 도 뺀다.
   유리병과 한 묶음인 NODES_REMOVED_WITH_GLASS_BOTTLE 의 node 와 mesh 도 뺀다.
3. 쓰이지 않게 된 bufferView 는 bin 에서 빼지 않고 그대로 둔다 (image 의 bufferView 도 남는다).

usage: python -I scripts/livingroom.py <living_room_core.gltf> <scene file>
"""
import json
import os
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from viewer import scene_file_gltf_path

NODES_REMOVED_WITH_GLASS_BOTTLE = ["59_BottleCap"]


def write_if_changed(path, data):
    if os.path.exists(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return
    with open(path, "wb") as f:
        f.write(data)


def png_info(data):
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    width, height, depth, color = struct.unpack(">IIBB", data[16:26])
    names = {0: "gray", 2: "rgb", 3: "palette", 4: "gray+alpha", 6: "rgba"}
    return f"{width}x{height} {names.get(color, color)} {depth}bit"


def convert(src_path, out_gltf):
    out_dir = os.path.dirname(out_gltf)
    src_dir = os.path.dirname(os.path.abspath(src_path))
    with open(src_path, encoding="utf-8") as f:
        gltf = json.load(f)
    assert len(gltf["buffers"]) == 1
    bin_name = gltf["buffers"][0]["uri"]
    with open(os.path.join(src_dir, bin_name), "rb") as f:
        bin_data = f.read()

    os.makedirs(out_dir, exist_ok=True)
    report = {"images": [], "removed": []}

    # ModelConvert 는 material 이 쓰지 않는 image 에 texture option 0xFF 를 주고, 그 image 를 DDS 로 바꿀 때 ASSERT 에 걸린다.
    # 그래서 material 이 가리키지 않는 texture 와 image 를 빼고 index 를 다시 매긴다.
    def texture_refs():
        for material in gltf["materials"]:
            for holder in [material, material.get("pbrMetallicRoughness", {})]:
                for key, value in holder.items():
                    if key.endswith("Texture") and isinstance(value, dict) and "index" in value:
                        yield value
    used_textures = sorted({ref["index"] for ref in texture_refs()})
    texture_remap = {old: new for new, old in enumerate(used_textures)}
    for ref in texture_refs():
        ref["index"] = texture_remap[ref["index"]]
    textures = [gltf["textures"][i] for i in used_textures]
    used_images = sorted({t["source"] for t in textures})
    image_remap = {old: new for new, old in enumerate(used_images)}
    report["unused_images_dropped"] = [gltf["images"][i].get("name") for i in range(len(gltf["images"])) if i not in image_remap]
    for t in textures:
        t["source"] = image_remap[t["source"]]
    gltf["textures"] = textures
    gltf["images"] = [gltf["images"][i] for i in used_images]

    ext_for_mime = {"image/png": ".png", "image/jpeg": ".jpg"}
    for index, image in enumerate(gltf.get("images", [])):
        if "bufferView" not in image:
            continue
        view = gltf["bufferViews"][image.pop("bufferView")]
        start = view.get("byteOffset", 0)
        data = bin_data[start:start + view["byteLength"]]
        safe = "".join(c if c.isalnum() else "_" for c in image.get("name", f"image{index}"))
        file_name = f"textures/{index:02d}_{safe}{ext_for_mime[image.pop('mimeType')]}"
        os.makedirs(os.path.join(out_dir, "textures"), exist_ok=True)
        write_if_changed(os.path.join(out_dir, file_name), data)
        image["uri"] = file_name
        report["images"].append((image.get("name"), file_name, png_info(data) if file_name.endswith(".png") else ""))

    blend = {i for i, m in enumerate(gltf["materials"]) if m.get("alphaMode") == "BLEND"}
    removed_meshes = set()
    for mesh_index, mesh in enumerate(gltf["meshes"]):
        kept = [p for p in mesh["primitives"] if p.get("material") not in blend]
        for p in mesh["primitives"]:
            if p.get("material") in blend:
                report["removed"].append({"material": gltf["materials"][p["material"]]["name"], "mesh": mesh["name"]})
        mesh["primitives"] = kept
        if not kept:
            removed_meshes.add(mesh_index)

    for node in gltf["nodes"]:
        if node["name"] in NODES_REMOVED_WITH_GLASS_BOTTLE:
            removed_meshes.add(node["mesh"])
            report["removed"].append({"material": "(bundled with glass bottle)", "mesh": gltf["meshes"][node["mesh"]]["name"]})

    removed_nodes = set()
    for node_index, node in enumerate(gltf["nodes"]):
        if node.get("mesh") in removed_meshes:
            assert not node.get("children")
            removed_nodes.add(node_index)
            for r in report["removed"]:
                if r["mesh"] == gltf["meshes"][node["mesh"]]["name"]:
                    r.setdefault("nodes", []).append(node.get("name"))

    mesh_remap = {}
    meshes = []
    for i, mesh in enumerate(gltf["meshes"]):
        if i not in removed_meshes:
            mesh_remap[i] = len(meshes)
            meshes.append(mesh)
    node_remap = {}
    nodes = []
    for i, node in enumerate(gltf["nodes"]):
        if i not in removed_nodes:
            node_remap[i] = len(nodes)
            nodes.append(node)
    for node in nodes:
        if "mesh" in node:
            node["mesh"] = mesh_remap[node["mesh"]]
        if "children" in node:
            node["children"] = [node_remap[c] for c in node["children"] if c in node_remap]
    for scene in gltf["scenes"]:
        scene["nodes"] = [node_remap[n] for n in scene["nodes"] if n in node_remap]
    gltf["meshes"] = meshes
    gltf["nodes"] = nodes

    write_if_changed(out_gltf, json.dumps(gltf, indent=1).replace("\n", os.linesep).encode("utf-8"))
    write_if_changed(os.path.join(out_dir, bin_name), bin_data)
    print(json.dumps(report, indent=1, ensure_ascii=False))


def main():
    if len(sys.argv) != 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    gltf_path = scene_file_gltf_path(sys.argv[2])
    convert(sys.argv[1], str(gltf_path))
    print(f"glTF: {gltf_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
