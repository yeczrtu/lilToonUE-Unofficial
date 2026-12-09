#include "lilToonUfbxBridge.h"

#include "../../ufbx.h"

#include <initializer_list>
#include <math.h>
#include <string.h>

namespace
{
template <typename BridgeType, typename UfbxType>
const BridgeType* ToBridge(const UfbxType* Value)
{
	return reinterpret_cast<const BridgeType*>(Value);
}

template <typename BridgeType, typename UfbxType>
BridgeType* ToBridge(UfbxType* Value)
{
	return reinterpret_cast<BridgeType*>(Value);
}

template <typename UfbxType, typename BridgeType>
const UfbxType* ToUfbx(const BridgeType* Value)
{
	return reinterpret_cast<const UfbxType*>(Value);
}

template <typename UfbxType, typename BridgeType>
UfbxType* ToUfbx(BridgeType* Value)
{
	return reinterpret_cast<UfbxType*>(Value);
}

ltu_string ToString(ufbx_string Value)
{
	ltu_string Result = {};
	Result.data = Value.data;
	Result.length = Value.length;
	return Result;
}

ltu_vec3 ToVec3(ufbx_vec3 Value)
{
	ltu_vec3 Result = {};
	Result.x = Value.x;
	Result.y = Value.y;
	Result.z = Value.z;
	return Result;
}

ltu_quat ToQuat(ufbx_quat Value)
{
	ltu_quat Result = {};
	Result.x = Value.x;
	Result.y = Value.y;
	Result.z = Value.z;
	Result.w = Value.w;
	return Result;
}

ltu_transform ToTransform(ufbx_transform Value)
{
	ltu_transform Result = {};
	Result.translation = ToVec3(Value.translation);
	Result.rotation = ToQuat(Value.rotation);
	Result.scale = ToVec3(Value.scale);
	return Result;
}

bool MakeAxisMatrix(
	ufbx_coordinate_axes SourceAxes,
	ufbx_coordinate_axes TargetAxes,
	bool bIncludeSigns,
	ufbx_matrix& OutMatrix)
{
	if (!ufbx_coordinate_axes_valid(SourceAxes) ||
		!ufbx_coordinate_axes_valid(TargetAxes))
	{
		return false;
	}

	const uint32_t Source[] = {
		static_cast<uint32_t>(SourceAxes.right),
		static_cast<uint32_t>(SourceAxes.up),
		static_cast<uint32_t>(SourceAxes.front),
	};
	const uint32_t Target[] = {
		static_cast<uint32_t>(TargetAxes.right),
		static_cast<uint32_t>(TargetAxes.up),
		static_cast<uint32_t>(TargetAxes.front),
	};

	OutMatrix = {};
	for (size_t AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
	{
		const uint32_t SourceAxis = Source[AxisIndex];
		const uint32_t TargetAxis = Target[AxisIndex];
		const double Sign = bIncludeSigns && ((SourceAxis ^ TargetAxis) & 1u) != 0
			? -1.0
			: 1.0;
		OutMatrix.cols[SourceAxis >> 1u].v[TargetAxis >> 1u] = Sign;
	}
	return true;
}

bool MakeUnityAxisMatrix(
	const ufbx_scene* Scene,
	bool bIncludeSigns,
	ufbx_matrix& OutMatrix)
{
	const ufbx_coordinate_axes UnityAxes = {
		UFBX_COORDINATE_AXIS_POSITIVE_X,
		UFBX_COORDINATE_AXIS_POSITIVE_Y,
		UFBX_COORDINATE_AXIS_POSITIVE_Z,
	};
	return Scene && MakeAxisMatrix(
		Scene->settings.axes,
		UnityAxes,
		bIncludeSigns,
		OutMatrix);
}

void MirrorMatrixDestinationY(ufbx_matrix& Matrix)
{
	for (size_t Column = 0; Column < 4; ++Column)
	{
		Matrix.cols[Column].y = -Matrix.cols[Column].y;
	}
}

ufbx_matrix MakeMirrorYMatrix(bool bMirror)
{
	ufbx_matrix Result = ufbx_identity_matrix;
	if (bMirror)
	{
		Result.cols[1].y = -1.0;
	}
	return Result;
}

ufbx_matrix MakeMirrorXMatrix()
{
	ufbx_matrix Result = ufbx_identity_matrix;
	Result.cols[0].x = -1.0;
	return Result;
}

ufbx_matrix MakeProperConjugationBasis(ufbx_matrix Matrix)
{
	if (ufbx_matrix_determinant(&Matrix) < 0.0)
	{
		for (size_t Column = 0; Column < 3; ++Column)
		{
			for (size_t Row = 0; Row < 3; ++Row)
			{
				Matrix.cols[Column].v[Row] = -Matrix.cols[Column].v[Row];
			}
		}
	}
	return Matrix;
}

bool IsFiniteMatrix3x3(const ufbx_matrix& Matrix)
{
	for (size_t Column = 0; Column < 3; ++Column)
	{
		for (size_t Row = 0; Row < 3; ++Row)
		{
			if (!isfinite(Matrix.cols[Column].v[Row]))
			{
				return false;
			}
		}
	}
	return true;
}

bool IsSignedPermutationMatrix(const ufbx_matrix& Matrix)
{
	if (!IsFiniteMatrix3x3(Matrix))
	{
		return false;
	}
	for (size_t Row = 0; Row < 3; ++Row)
	{
		int EntryCount = 0;
		for (size_t Column = 0; Column < 3; ++Column)
		{
			const double Value = Matrix.cols[Column].v[Row];
			if (fabs(Value) > 0.5)
			{
				if (fabs(fabs(Value) - 1.0) > 1.0e-9)
				{
					return false;
				}
				++EntryCount;
			}
			else if (fabs(Value) > 1.0e-9)
			{
				return false;
			}
		}
		if (EntryCount != 1)
		{
			return false;
		}
	}
	for (size_t Column = 0; Column < 3; ++Column)
	{
		int EntryCount = 0;
		for (size_t Row = 0; Row < 3; ++Row)
		{
			EntryCount += fabs(Matrix.cols[Column].v[Row]) > 0.5 ? 1 : 0;
		}
		if (EntryCount != 1)
		{
			return false;
		}
	}
	return true;
}

bool GetScaleComponentPermutation(
	const ufbx_matrix& Matrix,
	uint8_t OutComponents[3])
{
	if (!IsSignedPermutationMatrix(Matrix))
	{
		return false;
	}
	bool UsedInputs[3] = {};
	for (size_t Output = 0; Output < 3; ++Output)
	{
		int Input = -1;
		for (size_t Candidate = 0; Candidate < 3; ++Candidate)
		{
			if (fabs(Matrix.cols[Candidate].v[Output]) > 0.5)
			{
				Input = static_cast<int>(Candidate);
				break;
			}
		}
		if (Input < 0 || UsedInputs[Input])
		{
			return false;
		}
		UsedInputs[Input] = true;
		OutComponents[Output] = static_cast<uint8_t>(Input);
	}
	return true;
}

ufbx_quat GetUnityUnbakedRootRotation(const ufbx_scene* Scene)
{
	ufbx_matrix AxisMatrix = {};
	if (!MakeUnityAxisMatrix(Scene, true, AxisMatrix))
	{
		return ufbx_identity_quat;
	}
	if (ufbx_matrix_determinant(&AxisMatrix) < 0.0)
	{
		for (size_t Column = 0; Column < 3; ++Column)
		{
			for (size_t Row = 0; Row < 3; ++Row)
			{
				AxisMatrix.cols[Column].v[Row] = -AxisMatrix.cols[Column].v[Row];
			}
		}
	}
	return ufbx_matrix_to_transform(&AxisMatrix).rotation;
}

ufbx_transform GetUnityUnbakedLocalTransform(const ufbx_node* Node)
{
	ufbx_transform Result = ufbx_matrix_to_transform(&Node->node_to_parent);
	Result.translation.x = -Result.translation.x;
	Result.rotation.y = -Result.rotation.y;
	Result.rotation.z = -Result.rotation.z;
	if (!Node->is_root && Node->node_depth <= 1)
	{
		Result.rotation = ufbx_quat_normalize(ufbx_quat_mul(
			GetUnityUnbakedRootRotation(Node->element.scene),
			Result.rotation));
	}
	return Result;
}

ufbx_transform GetUnityBakedLocalTransform(const ufbx_node* Node)
{
	ufbx_matrix AxisPermutation = {};
	// Unity's baked scene is left handed: FBX's front axis points toward -Z.
	// Keep the source axis signs as well as their permutation. Dropping signs
	// reverses authored translations and rotations on signed-axis FBX files.
	if (!MakeAxisMatrix(Node->element.scene->settings.axes,
		ufbx_axes_left_handed_y_up, true, AxisPermutation))
	{
		return ufbx_matrix_to_transform(&Node->node_to_parent);
	}
	const ufbx_matrix InversePermutation = ufbx_matrix_invert(&AxisPermutation);
	const ufbx_matrix Prefix = ufbx_matrix_mul(&AxisPermutation, &Node->node_to_parent);
	const ufbx_matrix Converted = ufbx_matrix_mul(&Prefix, &InversePermutation);
	return ufbx_matrix_to_transform(&Converted);
}

bool GetUnrealFromUnityLocalMapping(
	const ufbx_node* Node,
	bool bBakeAxisConversion,
	ltu_local_transform_mapping& OutMapping)
{
	OutMapping = {};
	if (!Node || Node->is_root || !Node->element.scene)
	{
		return false;
	}

	const ufbx_scene* Scene = Node->element.scene;
	ufbx_matrix UeAxisMatrix = {};
	if (!MakeAxisMatrix(
		Scene->settings.axes,
		ufbx_axes_left_handed_z_up,
		true,
		UeAxisMatrix))
	{
		return false;
	}
	const bool bUeMirrorsY = ufbx_matrix_determinant(&UeAxisMatrix) < 0.0;
	if (bUeMirrorsY)
	{
		MirrorMatrixDestinationY(UeAxisMatrix);
	}
	if (!IsFiniteMatrix3x3(UeAxisMatrix) ||
		fabs(ufbx_matrix_determinant(&UeAxisMatrix) - 1.0) > 1.0e-9)
	{
		return false;
	}

	const bool bTopLevel = Node->node_depth <= 1;
	const ufbx_matrix UeMirror = MakeMirrorYMatrix(bUeMirrorsY);
	const ufbx_matrix UeRawPosition = bTopLevel
		? ufbx_matrix_mul(&UeMirror, &UeAxisMatrix)
		: UeMirror;
	const ufbx_matrix UeMirrorRotation = MakeProperConjugationBasis(UeMirror);
	const ufbx_matrix UeRawRotation = bTopLevel
		? ufbx_matrix_mul(&UeMirrorRotation, &UeAxisMatrix)
		: UeMirrorRotation;

	ufbx_matrix UnityRawPosition = {};
	ufbx_matrix UnityRawRotation = {};
	ufbx_matrix UnityScaleToRaw = ufbx_identity_matrix;
	if (bBakeAxisConversion)
	{
		ufbx_matrix UnityAxisPermutation = {};
		if (!MakeAxisMatrix(Scene->settings.axes,
			ufbx_axes_left_handed_y_up, true, UnityAxisPermutation) ||
			!IsSignedPermutationMatrix(UnityAxisPermutation))
		{
			return false;
		}
		UnityRawPosition = UnityAxisPermutation;
		UnityRawRotation = MakeProperConjugationBasis(UnityAxisPermutation);
		UnityScaleToRaw = ufbx_matrix_invert(&UnityAxisPermutation);
	}
	else
	{
		const ufbx_matrix UnityMirrorX = MakeMirrorXMatrix();
		UnityRawPosition = UnityMirrorX;
		UnityRawRotation = MakeProperConjugationBasis(UnityMirrorX);
		if (bTopLevel)
		{
			const ufbx_transform RootTransform = {
				ufbx_zero_vec3,
				GetUnityUnbakedRootRotation(Scene),
				{ 1.0, 1.0, 1.0 },
			};
			const ufbx_matrix RootMatrix = ufbx_transform_to_matrix(&RootTransform);
			UnityRawRotation = ufbx_matrix_mul(&RootMatrix, &UnityRawRotation);
		}
	}

	const ufbx_matrix UnityPositionToRaw = ufbx_matrix_invert(&UnityRawPosition);
	const ufbx_matrix UnityRotationToRaw = ufbx_matrix_invert(&UnityRawRotation);
	const ufbx_matrix PositionMapping = ufbx_matrix_mul(&UeRawPosition, &UnityPositionToRaw);
	const ufbx_matrix RotationMapping = ufbx_matrix_mul(&UeRawRotation, &UnityRotationToRaw);
	if (!IsSignedPermutationMatrix(PositionMapping) ||
		!IsFiniteMatrix3x3(RotationMapping) ||
		fabs(ufbx_matrix_determinant(&RotationMapping) - 1.0) > 1.0e-9 ||
		!GetScaleComponentPermutation(
			UnityScaleToRaw,
			OutMapping.scale_component_from_unity))
	{
		return false;
	}

	const ufbx_quat RotationBasis =
		ufbx_quat_normalize(ufbx_matrix_to_transform(&RotationMapping).rotation);
	if (!isfinite(RotationBasis.x) || !isfinite(RotationBasis.y) ||
		!isfinite(RotationBasis.z) || !isfinite(RotationBasis.w))
	{
		return false;
	}

	OutMapping.position_from_unity_x = ToVec3(PositionMapping.cols[0]);
	OutMapping.position_from_unity_y = ToVec3(PositionMapping.cols[1]);
	OutMapping.position_from_unity_z = ToVec3(PositionMapping.cols[2]);
	OutMapping.rotation_basis = ToQuat(RotationBasis);
	OutMapping.valid = 1;
	return true;
}

// A curve with a single key has no neighbour to define its tangents, so uFBX gives it
// zero-length tangents, and "keep slope" extrapolation then divides zero by zero.
// Such a curve holds its one value instead.
void HoldSingleKeySlopeExtrapolation(ufbx_scene& Scene)
{
	for (ufbx_anim_curve* Curve : Scene.anim_curves)
	{
		if (!Curve || Curve->keyframes.count != 1)
		{
			continue;
		}
		for (ufbx_extrapolation* Extrapolation : {&Curve->pre_extrapolation, &Curve->post_extrapolation})
		{
			if (Extrapolation->mode == UFBX_EXTRAPOLATION_SLOPE)
			{
				Extrapolation->mode = UFBX_EXTRAPOLATION_CONSTANT;
			}
		}
	}
}

bool EqualsAsciiIgnoringCase(const ufbx_string& Value, const char* Expected)
{
	const size_t ExpectedLength = strlen(Expected);
	if (!Value.data || Value.length != ExpectedLength)
	{
		return false;
	}
	for (size_t Index = 0; Index < ExpectedLength; ++Index)
	{
		const char Lower = (Value.data[Index] >= 'A' && Value.data[Index] <= 'Z')
			? static_cast<char>(Value.data[Index] + ('a' - 'A'))
			: Value.data[Index];
		if (Lower != Expected[Index])
		{
			return false;
		}
	}
	return true;
}

// Blender writes each armature as an "Armature" null at the top of the scene with the
// bones below it. UE leaves that wrapper out of the skeleton when it holds one child;
// with several children it stays, or the other children's bones would be lost.
bool IsOmittedBlenderArmatureWrapper(const ufbx_scene& Scene, const ufbx_node& Node)
{
	const bool bBlenderFile =
		Scene.metadata.exporter == UFBX_EXPORTER_BLENDER_ASCII ||
		Scene.metadata.exporter == UFBX_EXPORTER_BLENDER_BINARY;
	const bool bTopLevel = !Node.parent || Node.parent == Scene.root_node;
	return bBlenderFile && bTopLevel && Node.children.count <= 1 &&
		EqualsAsciiIgnoringCase(Node.element.name, "armature");
}

// Whether the skeleton UE builds extends from a node up into this ancestor: nulls,
// meshes and bones below the scene root do, except an omitted Blender wrapper and a
// skinned mesh, which is skinned by the skeleton rather than part of it.
bool ExtendsSkeletonUpward(const ufbx_scene& Scene, const ufbx_node& Ancestor)
{
	if (!Ancestor.parent || &Ancestor == Scene.root_node)
	{
		return false;
	}
	switch (Ancestor.attrib_type)
	{
	case UFBX_ELEMENT_EMPTY:
		if (IsOmittedBlenderArmatureWrapper(Scene, Ancestor))
		{
			return false;
		}
		break;
	case UFBX_ELEMENT_MESH:
	case UFBX_ELEMENT_BONE:
		break;
	default:
		return false;
	}
	return !(Ancestor.mesh && Ancestor.mesh->skin_deformers.count > 0);
}
}

extern "C" {

ltu_scene* ltu_scene_load_memory(
	const void* Data,
	size_t Size,
	const ltu_load_options* Options,
	ltu_error* Error)
{
	if (Error)
	{
		Error->description[0] = '\0';
	}

	ufbx_load_opts LoadOptions = {};
	if (Options)
	{
		LoadOptions.ignore_animation = (Options->flags & LTU_LOAD_IGNORE_ANIMATION) != 0;
		LoadOptions.ignore_embedded = (Options->flags & LTU_LOAD_IGNORE_EMBEDDED) != 0;
		LoadOptions.skip_skin_vertices = (Options->flags & LTU_LOAD_SKIP_SKIN_VERTICES) != 0;
		LoadOptions.skip_mesh_parts = (Options->flags & LTU_LOAD_SKIP_MESH_PARTS) != 0;
		LoadOptions.file_size_estimate = Options->file_size_estimate;
		LoadOptions.filename.data = Options->filename.data;
		LoadOptions.filename.length = Options->filename.length;
	}

	// These limits are intentionally enforced inside the binary boundary so a
	// caller cannot accidentally make untrusted Unity-package FBX unbounded.
	LoadOptions.load_external_files = false;
	LoadOptions.node_depth_limit = 512;
	LoadOptions.temp_allocator.memory_limit = 1ull * 1024ull * 1024ull * 1024ull;
	LoadOptions.result_allocator.memory_limit = 1ull * 1024ull * 1024ull * 1024ull;
	LoadOptions.temp_allocator.allocation_limit = 2000000;
	LoadOptions.result_allocator.allocation_limit = 2000000;

	ufbx_error UfbxError = {};
	ufbx_scene* Scene = ufbx_load_memory(Data, Size, &LoadOptions, &UfbxError);
	if (Scene)
	{
		HoldSingleKeySlopeExtrapolation(*Scene);
	}
	if (!Scene && Error)
	{
		ufbx_format_error(Error->description, sizeof(Error->description), &UfbxError);
		Error->description[sizeof(Error->description) - 1] = '\0';
	}
	return ToBridge<ltu_scene>(Scene);
}

void ltu_scene_free(ltu_scene* Scene)
{
	ufbx_free_scene(ToUfbx<ufbx_scene>(Scene));
}

size_t ltu_scene_animation_count(const ltu_scene* Scene)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene); return Value ? Value->anim_stacks.count : 0;
}
ltu_string ltu_scene_animation_name(const ltu_scene* Scene, size_t Index)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene); return Value && Index < Value->anim_stacks.count ? ToString(Value->anim_stacks.data[Index]->name) : ltu_string{};
}
double ltu_scene_animation_begin(const ltu_scene* Scene, size_t Index)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene); return Value && Index < Value->anim_stacks.count ? Value->anim_stacks.data[Index]->time_begin : 0;
}
double ltu_scene_animation_end(const ltu_scene* Scene, size_t Index)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene); return Value && Index < Value->anim_stacks.count ? Value->anim_stacks.data[Index]->time_end : 0;
}
double ltu_scene_frame_rate(const ltu_scene* Scene)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene); return Value ? Value->settings.frames_per_second : 0;
}
uint32_t ltu_node_animation_groups(const ltu_scene* Scene, size_t Index, const ltu_node* Node)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene); const auto* Source = ToUfbx<ufbx_node>(Node);
	if (!Value || !Source || Index >= Value->anim_stacks.count) { return 0; }
	uint32_t Groups = 0;
	for (const auto* Layer : Value->anim_stacks.data[Index]->layers)
	{
		if (ufbx_find_anim_prop(Layer, &Source->element, "Lcl Translation")) { Groups |= 1; }
		if (ufbx_find_anim_prop(Layer, &Source->element, "Lcl Rotation")) { Groups |= 2; }
		if (ufbx_find_anim_prop(Layer, &Source->element, "Lcl Scaling")) { Groups |= 4; }
	}
	return Groups;
}
size_t ltu_scene_animation_other_property_count(const ltu_scene* Scene, size_t Index)
{
	const auto* Value = ToUfbx<ufbx_scene>(Scene);
	if (!Value || Index >= Value->anim_stacks.count) { return 0; }
	size_t Count = 0;
	for (const auto* Layer : Value->anim_stacks.data[Index]->layers)
	{
		for (const auto& Property : Layer->anim_props)
		{
			if (Property.element->type == UFBX_ELEMENT_ANIM_LAYER) { continue; }
			if (Property.element->type == UFBX_ELEMENT_NODE &&
				(!strcmp(Property.prop_name.data, "Lcl Translation") || !strcmp(Property.prop_name.data, "Lcl Rotation") || !strcmp(Property.prop_name.data, "Lcl Scaling"))) { continue; }
			++Count;
		}
	}
	return Count;
}
ltu_scene* ltu_scene_evaluate_animation(const ltu_scene* Scene, size_t Index, double Time, ltu_error* Error)
{
	if (Error) { Error->description[0] = '\0'; }
	const auto* Value = ToUfbx<ufbx_scene>(Scene);
	if (!Value || Index >= Value->anim_stacks.count || !isfinite(Time)) { return nullptr; }
	ufbx_evaluate_opts Options = {};
	Options.temp_allocator.memory_limit = Options.result_allocator.memory_limit = 1ull * 1024ull * 1024ull * 1024ull;
	Options.temp_allocator.allocation_limit = Options.result_allocator.allocation_limit = 2000000;
	Options.load_external_files = false;
	ufbx_error Detail = {};
	auto* Evaluated = ufbx_evaluate_scene(Value, Value->anim_stacks.data[Index]->anim, Time, &Options, &Detail);
	if (!Evaluated && Error) { ufbx_format_error(Error->description, sizeof(Error->description), &Detail); Error->description[sizeof(Error->description) - 1] = '\0'; }
	return ToBridge<ltu_scene>(Evaluated);
}

const ltu_node* ltu_scene_root_node(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? ToBridge<ltu_node>(Value->root_node) : nullptr;
}

double ltu_scene_unit_meters(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? static_cast<double>(Value->settings.unit_meters) : 0.0;
}

size_t ltu_scene_node_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->nodes.count : 0;
}

const ltu_node* ltu_scene_node_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->nodes.count ? ToBridge<ltu_node>(Value->nodes.data[Index]) : nullptr;
}

size_t ltu_scene_material_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->materials.count : 0;
}

const ltu_material* ltu_scene_material_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->materials.count ? ToBridge<ltu_material>(Value->materials.data[Index]) : nullptr;
}

size_t ltu_scene_mesh_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->meshes.count : 0;
}

const ltu_mesh* ltu_scene_mesh_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->meshes.count ? ToBridge<ltu_mesh>(Value->meshes.data[Index]) : nullptr;
}

size_t ltu_scene_skin_deformer_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->skin_deformers.count : 0;
}

const ltu_skin_deformer* ltu_scene_skin_deformer_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->skin_deformers.count ? ToBridge<ltu_skin_deformer>(Value->skin_deformers.data[Index]) : nullptr;
}

size_t ltu_scene_blend_deformer_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->blend_deformers.count : 0;
}

const ltu_blend_deformer* ltu_scene_blend_deformer_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->blend_deformers.count ? ToBridge<ltu_blend_deformer>(Value->blend_deformers.data[Index]) : nullptr;
}

size_t ltu_scene_blend_channel_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->blend_channels.count : 0;
}

const ltu_blend_channel* ltu_scene_blend_channel_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->blend_channels.count ? ToBridge<ltu_blend_channel>(Value->blend_channels.data[Index]) : nullptr;
}

size_t ltu_scene_blend_shape_count(const ltu_scene* Scene)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value ? Value->blend_shapes.count : 0;
}

const ltu_blend_shape* ltu_scene_blend_shape_at(const ltu_scene* Scene, size_t Index)
{
	const ufbx_scene* Value = ToUfbx<ufbx_scene>(Scene);
	return Value && Index < Value->blend_shapes.count ? ToBridge<ltu_blend_shape>(Value->blend_shapes.data[Index]) : nullptr;
}

ltu_string ltu_node_name(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_node_element_id(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? Value->element_id : UINT32_MAX;
}

size_t ltu_node_child_count(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? Value->children.count : 0;
}

const ltu_node* ltu_node_child_at(const ltu_node* Node, size_t Index)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value && Index < Value->children.count ? ToBridge<ltu_node>(Value->children.data[Index]) : nullptr;
}

size_t ltu_node_connection_children(const ltu_node* Node, const ltu_node** Children, size_t Capacity)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	if (!Value)
	{
		return 0;
	}

	// connections_dst is stably sorted by destination and property names, so the
	// propertyless parent links of one node keep their order in the file.
	size_t Count = 0;
	for (size_t Index = 0; Index < Value->element.connections_dst.count; ++Index)
	{
		const ufbx_connection& Connection = Value->element.connections_dst.data[Index];
		if (Connection.src_prop.length > 0 || Connection.dst_prop.length > 0)
		{
			continue;
		}
		const ufbx_node* Child = ufbx_as_node(Connection.src);
		if (!Child || Child->parent != Value)
		{
			continue;
		}
		if (Children && Count < Capacity)
		{
			Children[Count] = ToBridge<ltu_node>(Child);
		}
		++Count;
	}
	return Count;
}

const ltu_mesh* ltu_node_mesh(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? ToBridge<ltu_mesh>(Value->mesh) : nullptr;
}

size_t ltu_node_material_count(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? Value->materials.count : 0;
}

const ltu_material* ltu_node_material_at(const ltu_node* Node, size_t Index)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value && Index < Value->materials.count ? ToBridge<ltu_material>(Value->materials.data[Index]) : nullptr;
}

ltu_transform ltu_node_local_transform(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? ToTransform(GetUnityUnbakedLocalTransform(Value)) : ltu_transform{};
}

ltu_transform ltu_node_baked_local_transform(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? ToTransform(GetUnityBakedLocalTransform(Value)) : ltu_transform{};
}

int ltu_node_unreal_from_unity_local_mapping(
	const ltu_node* Node,
	int BakeAxisConversion,
	ltu_local_transform_mapping* Mapping)
{
	if (!Mapping)
	{
		return 0;
	}
	return GetUnrealFromUnityLocalMapping(
		ToUfbx<ufbx_node>(Node),
		BakeAxisConversion != 0,
		*Mapping) ? 1 : 0;
}

ltu_vec3 ltu_node_local_scale(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value ? ToVec3(Value->local_transform.scale) : ltu_vec3{};
}

int ltu_node_is_lod_group(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value && Value->attrib_type == UFBX_ELEMENT_LOD_GROUP;
}

int ltu_node_is_bone(const ltu_node* Node)
{
	const ufbx_node* Value = ToUfbx<ufbx_node>(Node);
	return Value && Value->bone != nullptr;
}

const ltu_node* ltu_find_unreal_skeleton_root(
	const ltu_scene* Scene,
	const ltu_node* SeedNode)
{
	const ufbx_scene* SceneValue = ToUfbx<ufbx_scene>(Scene);
	const ufbx_node* Root = ToUfbx<ufbx_node>(SeedNode);
	if (!SceneValue || !Root)
	{
		return nullptr;
	}
	// The root is the topmost ancestor reached while every step up extends the skeleton.
	while (Root->parent && ExtendsSkeletonUpward(*SceneValue, *Root->parent))
	{
		Root = Root->parent;
	}
	return ToBridge<ltu_node>(Root);
}

ltu_string ltu_mesh_name(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_mesh_element_id(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->element_id : UINT32_MAX;
}

size_t ltu_mesh_instance_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->instances.count : 0;
}

const ltu_node* ltu_mesh_instance_at(const ltu_mesh* Mesh, size_t Index)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && Index < Value->instances.count ? ToBridge<ltu_node>(Value->instances.data[Index]) : nullptr;
}

size_t ltu_mesh_material_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->materials.count : 0;
}

const ltu_material* ltu_mesh_material_at(const ltu_mesh* Mesh, size_t Index)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && Index < Value->materials.count ? ToBridge<ltu_material>(Value->materials.data[Index]) : nullptr;
}

size_t ltu_mesh_face_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->num_faces : 0;
}

size_t ltu_mesh_face_material_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->face_material.count : 0;
}

uint32_t ltu_mesh_face_material_at(const ltu_mesh* Mesh, size_t FaceIndex)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && FaceIndex < Value->face_material.count ? Value->face_material.data[FaceIndex] : 0;
}

size_t ltu_mesh_material_part_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->material_parts.count : 0;
}

size_t ltu_mesh_material_part_face_count(const ltu_mesh* Mesh, size_t MaterialIndex)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && MaterialIndex < Value->material_parts.count ? Value->material_parts.data[MaterialIndex].face_indices.count : 0;
}

size_t ltu_mesh_material_part_usage_order_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->material_part_usage_order.count : 0;
}

uint32_t ltu_mesh_material_part_usage_order_at(const ltu_mesh* Mesh, size_t Index)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && Index < Value->material_part_usage_order.count ? Value->material_part_usage_order.data[Index] : UINT32_MAX;
}

size_t ltu_mesh_skin_deformer_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->skin_deformers.count : 0;
}

const ltu_skin_deformer* ltu_mesh_skin_deformer_at(const ltu_mesh* Mesh, size_t Index)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && Index < Value->skin_deformers.count ? ToBridge<ltu_skin_deformer>(Value->skin_deformers.data[Index]) : nullptr;
}

size_t ltu_mesh_blend_deformer_count(const ltu_mesh* Mesh)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value ? Value->blend_deformers.count : 0;
}

const ltu_blend_deformer* ltu_mesh_blend_deformer_at(const ltu_mesh* Mesh, size_t Index)
{
	const ufbx_mesh* Value = ToUfbx<ufbx_mesh>(Mesh);
	return Value && Index < Value->blend_deformers.count ? ToBridge<ltu_blend_deformer>(Value->blend_deformers.data[Index]) : nullptr;
}

ltu_string ltu_material_name(const ltu_material* Material)
{
	const ufbx_material* Value = ToUfbx<ufbx_material>(Material);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_material_element_id(const ltu_material* Material)
{
	const ufbx_material* Value = ToUfbx<ufbx_material>(Material);
	return Value ? Value->element_id : UINT32_MAX;
}

const ltu_texture* ltu_material_base_color_texture(const ltu_material* Material)
{
	const ufbx_material* Value = ToUfbx<ufbx_material>(Material);
	if (!Value)
	{
		return nullptr;
	}
	const ufbx_material_map& Diffuse = Value->fbx.diffuse_color;
	if (Diffuse.texture)
	{
		return ToBridge<ltu_texture>(Diffuse.texture);
	}
	const ufbx_material_map& BaseColor = Value->pbr.base_color;
	return BaseColor.texture
		? ToBridge<ltu_texture>(BaseColor.texture)
		: nullptr;
}

size_t ltu_material_texture_count(const ltu_material* Material)
{
	const ufbx_material* Value = ToUfbx<ufbx_material>(Material);
	return Value ? Value->textures.count : 0;
}

const ltu_texture* ltu_material_texture_at(const ltu_material* Material, size_t Index)
{
	const ufbx_material* Value = ToUfbx<ufbx_material>(Material);
	return Value && Index < Value->textures.count ? ToBridge<ltu_texture>(Value->textures.data[Index].texture) : nullptr;
}

ltu_string ltu_texture_name(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_texture_element_id(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value ? Value->element_id : UINT32_MAX;
}

ltu_string ltu_texture_absolute_filename(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value ? ToString(Value->absolute_filename) : ltu_string{};
}

ltu_string ltu_texture_relative_filename(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value ? ToString(Value->relative_filename) : ltu_string{};
}

size_t ltu_texture_layer_count(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value ? Value->layers.count : 0;
}

const ltu_texture* ltu_texture_layer_at(const ltu_texture* Texture, size_t Index)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value && Index < Value->layers.count ? ToBridge<ltu_texture>(Value->layers.data[Index].texture) : nullptr;
}

size_t ltu_texture_file_texture_count(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value ? Value->file_textures.count : 0;
}

const ltu_texture* ltu_texture_file_texture_at(const ltu_texture* Texture, size_t Index)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value && Index < Value->file_textures.count ? ToBridge<ltu_texture>(Value->file_textures.data[Index]) : nullptr;
}

const ltu_texture* ltu_texture_shader_main_texture(const ltu_texture* Texture)
{
	const ufbx_texture* Value = ToUfbx<ufbx_texture>(Texture);
	return Value && Value->shader ? ToBridge<ltu_texture>(Value->shader->main_texture) : nullptr;
}

ltu_string ltu_skin_deformer_name(const ltu_skin_deformer* Deformer)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_skin_deformer_element_id(const ltu_skin_deformer* Deformer)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value ? Value->element_id : UINT32_MAX;
}

size_t ltu_skin_deformer_cluster_count(const ltu_skin_deformer* Deformer)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value ? Value->clusters.count : 0;
}

const ltu_skin_cluster* ltu_skin_deformer_cluster_at(const ltu_skin_deformer* Deformer, size_t Index)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value && Index < Value->clusters.count ? ToBridge<ltu_skin_cluster>(Value->clusters.data[Index]) : nullptr;
}

size_t ltu_skin_deformer_vertex_count(const ltu_skin_deformer* Deformer)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value ? Value->vertices.count : 0;
}

size_t ltu_skin_deformer_vertex_weight_begin(const ltu_skin_deformer* Deformer, size_t VertexIndex)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value && VertexIndex < Value->vertices.count ? Value->vertices.data[VertexIndex].weight_begin : 0;
}

size_t ltu_skin_deformer_vertex_weight_count(const ltu_skin_deformer* Deformer, size_t VertexIndex)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value && VertexIndex < Value->vertices.count ? Value->vertices.data[VertexIndex].num_weights : 0;
}

size_t ltu_skin_deformer_weight_count(const ltu_skin_deformer* Deformer)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value ? Value->weights.count : 0;
}

uint32_t ltu_skin_deformer_weight_cluster_index(const ltu_skin_deformer* Deformer, size_t WeightIndex)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value && WeightIndex < Value->weights.count ? Value->weights.data[WeightIndex].cluster_index : UINT32_MAX;
}

double ltu_skin_deformer_weight_value(const ltu_skin_deformer* Deformer, size_t WeightIndex)
{
	const ufbx_skin_deformer* Value = ToUfbx<ufbx_skin_deformer>(Deformer);
	return Value && WeightIndex < Value->weights.count ? Value->weights.data[WeightIndex].weight : 0.0;
}

ltu_string ltu_skin_cluster_name(const ltu_skin_cluster* Cluster)
{
	const ufbx_skin_cluster* Value = ToUfbx<ufbx_skin_cluster>(Cluster);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_skin_cluster_element_id(const ltu_skin_cluster* Cluster)
{
	const ufbx_skin_cluster* Value = ToUfbx<ufbx_skin_cluster>(Cluster);
	return Value ? Value->element_id : UINT32_MAX;
}

const ltu_node* ltu_skin_cluster_bone_node(const ltu_skin_cluster* Cluster)
{
	const ufbx_skin_cluster* Value = ToUfbx<ufbx_skin_cluster>(Cluster);
	return Value ? ToBridge<ltu_node>(Value->bone_node) : nullptr;
}

size_t ltu_skin_cluster_weight_count(const ltu_skin_cluster* Cluster)
{
	const ufbx_skin_cluster* Value = ToUfbx<ufbx_skin_cluster>(Cluster);
	return Value ? Value->num_weights : 0;
}

uint32_t ltu_skin_cluster_vertex_at(const ltu_skin_cluster* Cluster, size_t Index)
{
	const ufbx_skin_cluster* Value = ToUfbx<ufbx_skin_cluster>(Cluster);
	return Value && Index < Value->vertices.count ? Value->vertices.data[Index] : UINT32_MAX;
}

double ltu_skin_cluster_weight_at(const ltu_skin_cluster* Cluster, size_t Index)
{
	const ufbx_skin_cluster* Value = ToUfbx<ufbx_skin_cluster>(Cluster);
	return Value && Index < Value->weights.count ? Value->weights.data[Index] : 0.0;
}

ltu_string ltu_blend_deformer_name(const ltu_blend_deformer* Deformer)
{
	const ufbx_blend_deformer* Value = ToUfbx<ufbx_blend_deformer>(Deformer);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_blend_deformer_element_id(const ltu_blend_deformer* Deformer)
{
	const ufbx_blend_deformer* Value = ToUfbx<ufbx_blend_deformer>(Deformer);
	return Value ? Value->element_id : UINT32_MAX;
}

size_t ltu_blend_deformer_channel_count(const ltu_blend_deformer* Deformer)
{
	const ufbx_blend_deformer* Value = ToUfbx<ufbx_blend_deformer>(Deformer);
	return Value ? Value->channels.count : 0;
}

const ltu_blend_channel* ltu_blend_deformer_channel_at(const ltu_blend_deformer* Deformer, size_t Index)
{
	const ufbx_blend_deformer* Value = ToUfbx<ufbx_blend_deformer>(Deformer);
	return Value && Index < Value->channels.count ? ToBridge<ltu_blend_channel>(Value->channels.data[Index]) : nullptr;
}

ltu_string ltu_blend_channel_name(const ltu_blend_channel* Channel)
{
	const ufbx_blend_channel* Value = ToUfbx<ufbx_blend_channel>(Channel);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_blend_channel_element_id(const ltu_blend_channel* Channel)
{
	const ufbx_blend_channel* Value = ToUfbx<ufbx_blend_channel>(Channel);
	return Value ? Value->element_id : UINT32_MAX;
}

size_t ltu_blend_channel_keyframe_count(const ltu_blend_channel* Channel)
{
	const ufbx_blend_channel* Value = ToUfbx<ufbx_blend_channel>(Channel);
	return Value ? Value->keyframes.count : 0;
}

const ltu_blend_shape* ltu_blend_channel_keyframe_shape_at(const ltu_blend_channel* Channel, size_t Index)
{
	const ufbx_blend_channel* Value = ToUfbx<ufbx_blend_channel>(Channel);
	return Value && Index < Value->keyframes.count ? ToBridge<ltu_blend_shape>(Value->keyframes.data[Index].shape) : nullptr;
}

double ltu_blend_channel_keyframe_target_weight(const ltu_blend_channel* Channel, size_t Index)
{
	const ufbx_blend_channel* Value = ToUfbx<ufbx_blend_channel>(Channel);
	return Value && Index < Value->keyframes.count ? Value->keyframes.data[Index].target_weight : 0.0;
}

const ltu_blend_shape* ltu_blend_channel_target_shape(const ltu_blend_channel* Channel)
{
	const ufbx_blend_channel* Value = ToUfbx<ufbx_blend_channel>(Channel);
	return Value ? ToBridge<ltu_blend_shape>(Value->target_shape) : nullptr;
}

ltu_string ltu_blend_shape_name(const ltu_blend_shape* Shape)
{
	const ufbx_blend_shape* Value = ToUfbx<ufbx_blend_shape>(Shape);
	return Value ? ToString(Value->name) : ltu_string{};
}

uint32_t ltu_blend_shape_element_id(const ltu_blend_shape* Shape)
{
	const ufbx_blend_shape* Value = ToUfbx<ufbx_blend_shape>(Shape);
	return Value ? Value->element_id : UINT32_MAX;
}

} // extern "C"
