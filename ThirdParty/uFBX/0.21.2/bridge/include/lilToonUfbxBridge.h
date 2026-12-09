#pragma once

/*
 * Stable, allocation-free C view over the pinned uFBX scene.
 *
 * Keep this header deliberately independent from ufbx.h. UnrealBuildTool
 * scans every header reachable from a module and the full uFBX header causes
 * pathological memory consumption during clean BuildPlugin builds.
 * Returned pointers and strings are borrowed from the scene and remain valid
 * until ltu_scene_free().
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ltu_scene ltu_scene;
typedef struct ltu_node ltu_node;
typedef struct ltu_mesh ltu_mesh;
typedef struct ltu_material ltu_material;
typedef struct ltu_texture ltu_texture;
typedef struct ltu_skin_deformer ltu_skin_deformer;
typedef struct ltu_skin_cluster ltu_skin_cluster;
typedef struct ltu_blend_deformer ltu_blend_deformer;
typedef struct ltu_blend_channel ltu_blend_channel;
typedef struct ltu_blend_shape ltu_blend_shape;

typedef struct ltu_string {
	const char *data;
	size_t length;
} ltu_string;

typedef struct ltu_vec3 {
	double x;
	double y;
	double z;
} ltu_vec3;

typedef struct ltu_quat {
	double x;
	double y;
	double z;
	double w;
} ltu_quat;

typedef struct ltu_transform {
	ltu_vec3 translation;
	ltu_quat rotation;
	ltu_vec3 scale;
} ltu_transform;

/** Exact Unity node-local delta conversion used by UE 5.8's uFBX importer. */
typedef struct ltu_local_transform_mapping {
	ltu_vec3 position_from_unity_x;
	ltu_vec3 position_from_unity_y;
	ltu_vec3 position_from_unity_z;
	ltu_quat rotation_basis;
	uint8_t scale_component_from_unity[3];
	int valid;
} ltu_local_transform_mapping;

typedef struct ltu_error {
	char description[2048];
} ltu_error;

enum ltu_load_flag {
	LTU_LOAD_IGNORE_ANIMATION = 0x01u,
	LTU_LOAD_IGNORE_EMBEDDED = 0x02u,
	LTU_LOAD_SKIP_SKIN_VERTICES = 0x04u,
	LTU_LOAD_SKIP_MESH_PARTS = 0x08u
};

typedef struct ltu_load_options {
	uint32_t flags;
	uint64_t file_size_estimate;
	ltu_string filename;
} ltu_load_options;

/* Loading. Security limits are enforced inside the prebuilt bridge library. */
ltu_scene *ltu_scene_load_memory(
	const void *data,
	size_t size,
	const ltu_load_options *options,
	ltu_error *error);
void ltu_scene_free(ltu_scene *scene);

/* Embedded animation takes. Evaluated scenes own their storage and use the same
 * node identities and coordinate conversion functions as the source scene. */
size_t ltu_scene_animation_count(const ltu_scene *scene);
ltu_string ltu_scene_animation_name(const ltu_scene *scene, size_t index);
double ltu_scene_animation_begin(const ltu_scene *scene, size_t index);
double ltu_scene_animation_end(const ltu_scene *scene, size_t index);
double ltu_scene_frame_rate(const ltu_scene *scene);
/* Authored TRS groups: translation=1, rotation=2, scale=4. */
uint32_t ltu_node_animation_groups(const ltu_scene *scene, size_t animation_index, const ltu_node *node);
size_t ltu_scene_animation_other_property_count(const ltu_scene *scene, size_t animation_index);
ltu_scene *ltu_scene_evaluate_animation(const ltu_scene *scene, size_t animation_index, double time, ltu_error *error);

/* Scene order. */
const ltu_node *ltu_scene_root_node(const ltu_scene *scene);
/* Number of metres represented by one source scene unit, or 0.0 if unknown. */
double ltu_scene_unit_meters(const ltu_scene *scene);
size_t ltu_scene_node_count(const ltu_scene *scene);
const ltu_node *ltu_scene_node_at(const ltu_scene *scene, size_t index);
size_t ltu_scene_material_count(const ltu_scene *scene);
const ltu_material *ltu_scene_material_at(const ltu_scene *scene, size_t index);
size_t ltu_scene_mesh_count(const ltu_scene *scene);
const ltu_mesh *ltu_scene_mesh_at(const ltu_scene *scene, size_t index);
size_t ltu_scene_skin_deformer_count(const ltu_scene *scene);
const ltu_skin_deformer *ltu_scene_skin_deformer_at(const ltu_scene *scene, size_t index);
size_t ltu_scene_blend_deformer_count(const ltu_scene *scene);
const ltu_blend_deformer *ltu_scene_blend_deformer_at(const ltu_scene *scene, size_t index);
size_t ltu_scene_blend_channel_count(const ltu_scene *scene);
const ltu_blend_channel *ltu_scene_blend_channel_at(const ltu_scene *scene, size_t index);
size_t ltu_scene_blend_shape_count(const ltu_scene *scene);
const ltu_blend_shape *ltu_scene_blend_shape_at(const ltu_scene *scene, size_t index);

/* Nodes and per-instance material order. */
ltu_string ltu_node_name(const ltu_node *node);
uint32_t ltu_node_element_id(const ltu_node *node);
size_t ltu_node_child_count(const ltu_node *node);
const ltu_node *ltu_node_child_at(const ltu_node *node, size_t index);
/*
 * Children in FBX Connections-section order: the order the Autodesk FBX SDK,
 * and therefore Unity's ModelImporter, enumerates them. ltu_node_child_at()
 * uses uFBX's element order instead. Writes at most `capacity` entries and
 * returns the number of plain parent connections to this node; a count that
 * differs from ltu_node_child_count() means the file does not prove the order.
 */
size_t ltu_node_connection_children(
	const ltu_node *node,
	const ltu_node **children,
	size_t capacity);
const ltu_mesh *ltu_node_mesh(const ltu_node *node);
size_t ltu_node_material_count(const ltu_node *node);
const ltu_material *ltu_node_material_at(const ltu_node *node, size_t index);
ltu_transform ltu_node_local_transform(const ltu_node *node);
ltu_transform ltu_node_baked_local_transform(const ltu_node *node);
int ltu_node_unreal_from_unity_local_mapping(
	const ltu_node *node,
	int bake_axis_conversion,
	ltu_local_transform_mapping *mapping);
ltu_vec3 ltu_node_local_scale(const ltu_node *node);
int ltu_node_is_lod_group(const ltu_node *node);
int ltu_node_is_bone(const ltu_node *node);
/* The skeleton root UE 5.8's importer picks for a bone, including its Blender armature
 * and scene-root rules (observed behavior). */
const ltu_node *ltu_find_unreal_skeleton_root(
	const ltu_scene *scene,
	const ltu_node *seed_node);

/* Mesh order, used-material parts, skin and morph attachment order. */
ltu_string ltu_mesh_name(const ltu_mesh *mesh);
uint32_t ltu_mesh_element_id(const ltu_mesh *mesh);
size_t ltu_mesh_instance_count(const ltu_mesh *mesh);
const ltu_node *ltu_mesh_instance_at(const ltu_mesh *mesh, size_t index);
size_t ltu_mesh_material_count(const ltu_mesh *mesh);
const ltu_material *ltu_mesh_material_at(const ltu_mesh *mesh, size_t index);
size_t ltu_mesh_face_count(const ltu_mesh *mesh);
size_t ltu_mesh_face_material_count(const ltu_mesh *mesh);
uint32_t ltu_mesh_face_material_at(const ltu_mesh *mesh, size_t face_index);
size_t ltu_mesh_material_part_count(const ltu_mesh *mesh);
size_t ltu_mesh_material_part_face_count(const ltu_mesh *mesh, size_t material_index);
size_t ltu_mesh_material_part_usage_order_count(const ltu_mesh *mesh);
uint32_t ltu_mesh_material_part_usage_order_at(const ltu_mesh *mesh, size_t index);
size_t ltu_mesh_skin_deformer_count(const ltu_mesh *mesh);
const ltu_skin_deformer *ltu_mesh_skin_deformer_at(const ltu_mesh *mesh, size_t index);
size_t ltu_mesh_blend_deformer_count(const ltu_mesh *mesh);
const ltu_blend_deformer *ltu_mesh_blend_deformer_at(const ltu_mesh *mesh, size_t index);

/* Materials and texture graph. Deliberately excludes texture->filename. */
ltu_string ltu_material_name(const ltu_material *material);
uint32_t ltu_material_element_id(const ltu_material *material);
const ltu_texture *ltu_material_base_color_texture(const ltu_material *material);
size_t ltu_material_texture_count(const ltu_material *material);
const ltu_texture *ltu_material_texture_at(const ltu_material *material, size_t index);
ltu_string ltu_texture_name(const ltu_texture *texture);
uint32_t ltu_texture_element_id(const ltu_texture *texture);
ltu_string ltu_texture_absolute_filename(const ltu_texture *texture);
ltu_string ltu_texture_relative_filename(const ltu_texture *texture);
size_t ltu_texture_layer_count(const ltu_texture *texture);
const ltu_texture *ltu_texture_layer_at(const ltu_texture *texture, size_t index);
size_t ltu_texture_file_texture_count(const ltu_texture *texture);
const ltu_texture *ltu_texture_file_texture_at(const ltu_texture *texture, size_t index);
const ltu_texture *ltu_texture_shader_main_texture(const ltu_texture *texture);

/* Skin/bone information. */
ltu_string ltu_skin_deformer_name(const ltu_skin_deformer *deformer);
uint32_t ltu_skin_deformer_element_id(const ltu_skin_deformer *deformer);
size_t ltu_skin_deformer_cluster_count(const ltu_skin_deformer *deformer);
const ltu_skin_cluster *ltu_skin_deformer_cluster_at(const ltu_skin_deformer *deformer, size_t index);
size_t ltu_skin_deformer_vertex_count(const ltu_skin_deformer *deformer);
size_t ltu_skin_deformer_vertex_weight_begin(const ltu_skin_deformer *deformer, size_t vertex_index);
size_t ltu_skin_deformer_vertex_weight_count(const ltu_skin_deformer *deformer, size_t vertex_index);
size_t ltu_skin_deformer_weight_count(const ltu_skin_deformer *deformer);
uint32_t ltu_skin_deformer_weight_cluster_index(const ltu_skin_deformer *deformer, size_t weight_index);
double ltu_skin_deformer_weight_value(const ltu_skin_deformer *deformer, size_t weight_index);
ltu_string ltu_skin_cluster_name(const ltu_skin_cluster *cluster);
uint32_t ltu_skin_cluster_element_id(const ltu_skin_cluster *cluster);
const ltu_node *ltu_skin_cluster_bone_node(const ltu_skin_cluster *cluster);
size_t ltu_skin_cluster_weight_count(const ltu_skin_cluster *cluster);
uint32_t ltu_skin_cluster_vertex_at(const ltu_skin_cluster *cluster, size_t index);
double ltu_skin_cluster_weight_at(const ltu_skin_cluster *cluster, size_t index);

/* Morph/deformer/channel/keyframe order. */
ltu_string ltu_blend_deformer_name(const ltu_blend_deformer *deformer);
uint32_t ltu_blend_deformer_element_id(const ltu_blend_deformer *deformer);
size_t ltu_blend_deformer_channel_count(const ltu_blend_deformer *deformer);
const ltu_blend_channel *ltu_blend_deformer_channel_at(const ltu_blend_deformer *deformer, size_t index);
ltu_string ltu_blend_channel_name(const ltu_blend_channel *channel);
uint32_t ltu_blend_channel_element_id(const ltu_blend_channel *channel);
size_t ltu_blend_channel_keyframe_count(const ltu_blend_channel *channel);
const ltu_blend_shape *ltu_blend_channel_keyframe_shape_at(const ltu_blend_channel *channel, size_t index);
double ltu_blend_channel_keyframe_target_weight(const ltu_blend_channel *channel, size_t index);
const ltu_blend_shape *ltu_blend_channel_target_shape(const ltu_blend_channel *channel);
ltu_string ltu_blend_shape_name(const ltu_blend_shape *shape);
uint32_t ltu_blend_shape_element_id(const ltu_blend_shape *shape);

#ifdef __cplusplus
}
#endif
