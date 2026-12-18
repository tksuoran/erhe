# Background scene save: outstanding work

Status: in progress

Scene saves and Prepare run on a worker with the scene read-only
(`doc/editor/scene_serialization.md` "Saving in the background";
`Scene_save_service`). Prepare (PC) and Prepare (Quest) write a LOD chain for
every prepared primitive (`doc/editor/lod.md`). This plan lists what remains.

## Open items

- Move the two synchronous scene saves onto the worker path.
  `Asset_manager::save_container` of a scene record calls
  `save_scene_gltf()`. A USD-backed scene saves on the main thread inside
  `Scene_save_service::start()`.
