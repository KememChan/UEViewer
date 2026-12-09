#ifndef __UMODEL_C_API_H__
#define __UMODEL_C_API_H__

/*
 * Minimal C ABI for the UEViewer core.
 *
 * The Rust GPUI frontend owns all UI state; this API only exposes the
 * package/object/mesh/export operations it needs. Handles are opaque and all
 * returned strings are UTF-8 and owned by the session until the next call or
 * session destruction.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct UModelSession UModelSession;

typedef struct UModelMeshData
{
	int          vertex_count;
	int          index_count;
	int          lod;
	const float* positions;   // 3 floats per vertex
	const float* normals;     // 3 floats per vertex
	const float* uvs;         // 2 floats per vertex
	const uint32_t* indices;  // 3 uint32 per triangle
	int          bone_influences; // influences per vertex: 8 for skeletal, 0 for static
	const int16_t* bone_indices; // bone_influences per vertex (skeletal meshes)
	const uint8_t* bone_weights; // bone_influences per vertex, 0..255 (skeletal meshes)
	float        bounds_min[3];
	float        bounds_max[3];
} UModelMeshData;

typedef struct UModelBone
{
	const char* name;
	int         parent_index;
	float       position[3];
	float       orientation[4]; // x, y, z, w
} UModelBone;

typedef struct UModelBonePose
{
	float position[3];
	float orientation[4]; // x, y, z, w
} UModelBonePose;

typedef struct UModelMorphDelta
{
	int   vertex_index;
	float position_delta[3];
	float normal_delta[3];
} UModelMorphDelta;

typedef struct UModelPackageList
{
	int          count;
	const char** names;
	const char** paths;
	const int64_t* sizes;          // file size in bytes
	const uint16_t* num_skeletal;  // counts, valid when scanned != 0
	const uint16_t* num_static;
	const uint16_t* num_animations;
	const uint16_t* num_textures;
	const uint8_t*  scanned;       // 1 when the package metrics are known
} UModelPackageList;

typedef struct UModelMeshSection
{
	int first_index;
	int index_count;
	int material_index;
} UModelMeshSection;

typedef struct UModelMaterialInfo
{
	const char* name;          // material object name
	const char* class_name;    // material class
	const char* diffuse_name;  // detected diffuse texture name, or ""
} UModelMaterialInfo;

typedef struct UModelTextureData
{
	int            width;
	int            height;
	const uint8_t* rgba;       // width * height * 4, top-left origin
} UModelTextureData;

UModelSession* umodel_session_create(void);
void           umodel_session_destroy(UModelSession* session);

const char* umodel_version(void);
const char* umodel_get_last_error(UModelSession* session);

// Replace the process-wide AES key list with the keys found in a keys.json
// file. Returns the number of keys now loaded.
int umodel_reload_aes_keys(const char* filename);

int umodel_set_game_override(UModelSession* session, int game);
int umodel_set_root(UModelSession* session, const char* path);
int umodel_load_package(UModelSession* session, const char* path);

int umodel_get_mesh_lod_count(UModelSession* session, int object_index);
int umodel_get_mesh_data(UModelSession* session, int object_index, int lod, UModelMeshData* out);
void umodel_release_mesh_data(UModelMeshData* data);

int umodel_find_packages(UModelSession* session, const char* pattern, UModelPackageList* out);
void umodel_release_package_list(UModelPackageList* list);

// Scan package export tables to fill the asset counts in UModelPackageList.
// This is the same scan the classic package browser runs; results are cached
// on disk next to the executable. The callback is invoked periodically from
// the calling thread and may return 0 to cancel.
typedef int (*UModelScanProgressFn)(int done, int total, const char* current, void* user);
int umodel_scan_packages(UModelSession* session, int force, UModelScanProgressFn progress, void* user);
// Free the session-owned package name/path arrays after the caller has copied
// them. With the full asset tree this is hundreds of thousands of strings.
void umodel_clear_packages(UModelSession* session);

// Per-LOD mesh sections. first_index/index_count index into the mesh's flat
// index buffer; material_index matches the array returned by
// umodel_get_materials().
int umodel_get_mesh_section_count(UModelSession* session, int object_index, int lod);
const UModelMeshSection* umodel_get_mesh_sections(UModelSession* session, int object_index, int lod);

int umodel_get_material_count(UModelSession* session, int object_index, int lod);
const UModelMaterialInfo* umodel_get_materials(UModelSession* session, int object_index, int lod);

// Decode a material texture. slot 0 = diffuse. Returns 1 on success; the RGBA
// buffer is owned by the session and stays valid until the next texture call.
int umodel_get_material_texture(UModelSession* session, int object_index, int lod, int material_index, int slot, UModelTextureData* out);
void umodel_release_texture_data(UModelTextureData* data);

void umodel_debug_imports(UModelSession* session, const char* path);
void umodel_debug_files(UModelSession* session, const char* pattern);
void umodel_debug_anim_bones(UModelSession* session, int object_index);
void umodel_debug_dump_all(UModelSession* session, const char* outPath);

int umodel_get_bone_count(UModelSession* session, int object_index);
const UModelBone* umodel_get_bones(UModelSession* session, int object_index);

// Animation. Sequences are collected on the mesh's skeleton from every
// AnimSequence package loaded for the mesh's character. Time is in seconds.
int umodel_get_animation_count(UModelSession* session, int object_index);
const char* umodel_get_animation_name(UModelSession* session, int object_index, int anim_index);
int umodel_get_animation_frame_count(UModelSession* session, int object_index, int anim_index);
float umodel_get_animation_rate(UModelSession* session, int object_index, int anim_index);
// Additive type: 0 = none, 1 = local-space base, 2 = rotation offset (mesh-space).
int umodel_get_animation_additive(UModelSession* session, int object_index, int anim_index);
int umodel_get_animation_bone_count(UModelSession* session, int object_index);
void umodel_debug_anim_tracks(UModelSession* session, int object_index, int anim_index);
// Sample a sequence at time_seconds into local bone transforms (same layout as
// umodel_get_bones). Returns the number of bones written, or 0 on failure.
int umodel_sample_animation(UModelSession* session, int object_index, int anim_index, float time_seconds, UModelBonePose* out, int max_bones);
// Load up to max_packages AnimSequence packages belonging to the mesh's
// character so their sequences attach to its skeleton. 0 = no limit.
// Returns the number of animation packages handled.
int umodel_load_character_animations(UModelSession* session, int object_index, int max_packages);

int umodel_get_morph_count(UModelSession* session, int object_index);
const char* umodel_get_morph_name(UModelSession* session, int object_index, int morph_index);
int umodel_get_morph_delta_count(UModelSession* session, int object_index, int morph_index, int lod);
const UModelMorphDelta* umodel_get_morph_deltas(UModelSession* session, int object_index, int morph_index, int lod);

// Export a mesh. format: 0 = uemodel, 1 = glTF, 2 = PSK, 3 = MD5.
// The directory is created if needed. Returns 1 on success.
int umodel_export_mesh(UModelSession* session, int object_index, const char* directory);
int umodel_export_mesh_format(UModelSession* session, int object_index, const char* directory, int format);

int umodel_get_object_count(UModelSession* session);
const char* umodel_get_object_name(UModelSession* session, int index);
const char* umodel_get_object_class(UModelSession* session, int index);
const char* umodel_get_object_package(UModelSession* session, int index);

int umodel_clear_objects(UModelSession* session);

#ifdef __cplusplus
}
#endif

#endif // __UMODEL_C_API_H__
