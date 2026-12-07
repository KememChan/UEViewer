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
	float        bounds_min[3];
	float        bounds_max[3];
} UModelMeshData;

typedef struct UModelPackageList
{
	int          count;
	const char** names;
	const char** paths;
} UModelPackageList;

UModelSession* umodel_session_create(void);
void           umodel_session_destroy(UModelSession* session);

const char* umodel_version(void);
const char* umodel_get_last_error(UModelSession* session);

int umodel_set_game_override(UModelSession* session, int game);
int umodel_set_root(UModelSession* session, const char* path);
int umodel_load_package(UModelSession* session, const char* path);

int umodel_get_mesh_data(UModelSession* session, int object_index, int lod, UModelMeshData* out);
void umodel_release_mesh_data(UModelMeshData* data);

int umodel_find_packages(UModelSession* session, const char* pattern, UModelPackageList* out);
void umodel_release_package_list(UModelPackageList* list);

int umodel_get_object_count(UModelSession* session);
const char* umodel_get_object_name(UModelSession* session, int index);
const char* umodel_get_object_class(UModelSession* session, int index);
const char* umodel_get_object_package(UModelSession* session, int index);

int umodel_clear_objects(UModelSession* session);

#ifdef __cplusplus
}
#endif

#endif // __UMODEL_C_API_H__
