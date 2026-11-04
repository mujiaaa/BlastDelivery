"""Import Cliff instruction images as cooked UI textures, preserving source alpha."""
from pathlib import Path
import unreal

root = Path(unreal.Paths.project_dir()).resolve()
destination = "/Game/Traversal/Doodles"
unreal.EditorAssetLibrary.make_directory(destination)
for source, name in (("blownup.png", "T_CliffBlastJump"), ("push.png", "T_CliffPush")):
    task = unreal.AssetImportTask()
    task.filename = str(root / "SourceArt" / "TraversalDoodles" / source)
    task.destination_path = destination
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.EditorAssetLibrary.load_asset(destination + "/" + name)
    if not isinstance(texture, unreal.Texture2D):
        raise RuntimeError("Failed to import " + name)
    texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_EDITOR_ICON)
    texture.set_editor_property("compression_no_alpha", False)
    texture.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    texture.set_editor_property("srgb", True)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    unreal.log("Imported Cliff doodle: " + texture.get_path_name())
