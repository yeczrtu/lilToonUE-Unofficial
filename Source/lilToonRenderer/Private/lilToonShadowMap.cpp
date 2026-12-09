#include "lilToonShadowMap.h"
#include "lilToonUserSceneTexture.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "ProfilingDebugging/CsvProfiler.h"
DECLARE_GPU_STAT_NAMED(lilShadowMaps, TEXT("lilToon Shadow Maps"));
CSV_DEFINE_CATEGORY(lilToonShadowMap, true);
#include "lilToonCharacterShadowComponent.h"
#include "lilToonEngineShadow.h"
#include "ShadowRendering.h"
#include "lilToonLightShadowSettingsComponent.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRenderPassesInternal.h"
#include "lilToonRenderResources.h"
#include "lilToonSceneProxyData.h"
#include "lilToonViewRenderContext.h"
#include "DynamicBufferAllocator.h"
#include "GPUScene.h"
#include "LightSceneProxy.h"
#include "MeshElementCollector.h"
#include "MeshPassProcessor.inl"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneManagement.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SimpleMeshDrawCommandPass.h"
#include "SystemTextures.h"
#include "Stats/Stats.h"
#include "HAL/IConsoleManager.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonShadowMapUniform, "lilShadowMap");
DEFINE_LOG_CATEGORY_STATIC(LoglilToonShadowMap, Log, All);
DECLARE_STATS_GROUP(TEXT("lilToon Shadow Map"), STATGROUP_lilToonShadowMap, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT(TEXT("Depth texture bytes"), STAT_lilShadowBytes, STATGROUP_lilToonShadowMap);
DECLARE_DWORD_COUNTER_STAT(TEXT("Rendered faces"), STAT_lilShadowFaces, STATGROUP_lilToonShadowMap);
DECLARE_DWORD_COUNTER_STAT(TEXT("Caster mesh batches"), STAT_lilShadowDraws, STATGROUP_lilToonShadowMap);
DECLARE_DWORD_COUNTER_STAT(TEXT("Unsupported meshes"), STAT_lilShadowExcluded, STATGROUP_lilToonShadowMap);
DECLARE_DWORD_COUNTER_STAT(TEXT("Character tiles"), STAT_lilShadowCharacters, STATGROUP_lilToonShadowMap);
DECLARE_DWORD_COUNTER_STAT(TEXT("Character candidates"), STAT_lilShadowCharacterCandidates, STATGROUP_lilToonShadowMap);
DECLARE_DWORD_COUNTER_STAT(TEXT("Character primitives removed from cascades"), STAT_lilShadowCharacterExcluded, STATGROUP_lilToonShadowMap);
DECLARE_CYCLE_STAT(TEXT("Collect and build"), STAT_lilShadowCollect, STATGROUP_lilToonShadowMap);

struct FlilToonShadowMapGraph
{
	TMap<const FViewInfo*, FlilToonShadowMapResources*> Groups;
};
RDG_REGISTER_BLACKBOARD_STRUCT(FlilToonShadowMapGraph);

namespace
{
TAutoConsoleVariable<int32> CVarShadowMapDebug(TEXT("r.lilToon.ShadowMap.Debug"), 0,
	TEXT("0: off, 1: cascade, 2: directional atlas, 3: local atlas, 4: local-light budget (RGB=lights/faces/point), ")
	TEXT("5: character tile covering the surface (shaded by its visibility), 6: character atlas region, ")
	TEXT("7: the main light's engine virtual shadow map (R visibility, G 1 where a page was mapped)."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarShadowMapLog(TEXT("r.lilToon.ShadowMap.Log"), 0,
	TEXT("Log atlas bytes, faces and collected batches for each shadow view group; 2 also logs each character tile."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarShadowMapCharacters(TEXT("r.lilToon.ShadowMap.Characters"), 1,
	TEXT("0: no character tiles, 1: character tiles, 2: diagnostic - render the tiles and remove those characters ")
	TEXT("from the cascades, but receivers ignore the tiles."), ECVF_RenderThreadSafe);
constexpr int32 ShadowMapGuardTexels = 2;
// Character and local faces use a 7x7 tent PCF (radius 3.5 texels), so keep 4 guard texels per edge.
// For point/rect cube faces, GuardScale over-renders 4 texels past 90 deg so filtering stays seamless in one face.
constexpr int32 CharacterShadowGuardTexels = 4;
constexpr int32 LocalShadowGuardTexels = 4;
// Character and local tiles use slope-scaled hardware bias of 1.5 (1.5*max(|sx|,|sy|) covers caster
// rasterization and bilinear comparison without creating deep silhouette holes at grazing angles).
constexpr float CharacterShadowRasterSlopeBias = 1.5f;
constexpr float CharacterShadowRasterConstantBias = 1.0f;
struct FFace
{
	FViewInfo* View = nullptr;
	FMatrix WorldToClip = FMatrix::Identity;
	FConvexVolume Frustum;
	FIntRect Rect;
	FIntPoint Extent;
	FVector Origin = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	const FLightSceneProxy* Light = nullptr;
	FlilToonLightShadowSettings Settings;
	float WorldTexelSize = 0;
	int32 Index = 0;
	bool bDirectional = false;
	bool bLocalAtlas = false; // a directional (character) face stored in the local atlas
	bool bPoint = false;
	int32 CharacterSlot = INDEX_NONE;
	double DepthRange = 0;
	float CharacterWeight = 1;
	float CharacterNormalBias = 0;
	float CharacterDepthBias = 0;
	TArray<const FPrimitiveSceneInfo*> Casters;
};

struct FDraw
{
	const FMeshBatch* Mesh;
	const FPrimitiveSceneProxy* Proxy;
	int32 StaticId;
};

FMatrix LightRotation(const FVector& Direction)
{
	const FVector Up = FMath::Abs(Direction.Z) > 0.99 ? FVector(0,1,0) : FVector(0,0,1);
	return FRotationMatrix::MakeFromXZ(Direction, Up).GetTransposed() *
		FMatrix(FPlane(0,0,1,0), FPlane(1,0,0,0), FPlane(0,1,0,0), FPlane(0,0,0,1));
}

// Like UE's shadow depth view (FProjectedShadowInfo::ModifyViewForShadow): camera origin and
// projection, light-aligned rotation, and only the cull frustum from the face. HISM / foliage
// choose LODs and instance cull distances from this view, not from the light-side face origin.
FViewInfo* CreateCasterGatherView(FRDGBuilder& GraphBuilder, const FViewInfo& Camera, const FFace& Face)
{
	FSceneViewInitOptions Options;
	Options.ViewFamily = Camera.Family;
	Options.ViewOrigin = Camera.ViewMatrices.GetViewOrigin();
	Options.ViewRotationMatrix = LightRotation(Face.Direction);
	Options.ProjectionMatrix = Camera.ViewMatrices.GetViewToClipNoAA();
	Options.SetViewRectangle(Camera.ViewRect);
	Options.LODDistanceFactor = Camera.LODDistanceFactor;
	Options.OverrideFarClippingPlaneDistance = Camera.SceneViewInitOptions.OverrideFarClippingPlaneDistance;
	FViewInfo* View = GraphBuilder.AllocObject<FViewInfo>(Options);
	View->ShaderMap = Camera.ShaderMap;
	View->ViewUniformBuffer = Face.View->ViewUniformBuffer;
	View->SetDynamicMeshElementsShadowCullFrustum(&Face.Frustum);
	return View;
}

class FShadowCollector
{
	class FCollector : public FMeshElementCollector
	{
	public:
		FCollector(ERHIFeatureLevel::Type Level, FSceneRenderingBulkObjectAllocator& A) : FMeshElementCollector(Level, A) {}
		using FMeshElementCollector::Start;
		using FMeshElementCollector::Finish;
		using FMeshElementCollector::AddViewMeshArrays;
		using FMeshElementCollector::SetPrimitive;
	};
	FSceneRenderingBulkObjectAllocator Allocator;
	FGlobalDynamicVertexBuffer VertexBuffer;
	FGlobalDynamicIndexBuffer IndexBuffer;
	FGlobalDynamicReadBuffer ReadBuffer;
	FSimpleElementCollector Simple[lilToon::ShadowMap::MaxFaces];
	FCollector Collector;
	TArray<FMeshBatchAndRelevance, SceneRenderingAllocator> DynamicMeshes[lilToon::ShadowMap::MaxFaces];
public:
	TArray<FDraw> Draws[lilToon::ShadowMap::MaxFaces];
	FShadowCollector(FRDGBuilder& GraphBuilder, const FViewInfo& Camera, TArray<FFace>& Faces)
		: Collector(Camera.GetFeatureLevel(), Allocator)
	{
		auto& Cmd = GraphBuilder.RHICmdList;
		VertexBuffer.Init(Cmd); IndexBuffer.Init(Cmd); ReadBuffer.InitResource(Cmd);
		Collector.Start(Cmd, VertexBuffer, IndexBuffer, ReadBuffer);
		TArray<const FSceneView*> Views, StandardViews;
		TMap<const FPrimitiveSceneInfo*, uint32> Membership;
		for (int32 I = 0; I < Faces.Num(); ++I)
		{
			auto& Face = Faces[I];
			Views.Add(Face.View);
			Collector.AddViewMeshArrays(Face.View, &DynamicMeshes[I], &Simple[I], &Face.View->DynamicPrimitiveCollector);
			for (const auto* Primitive : Face.Casters) Membership.FindOrAdd(Primitive) |= 1u << I;
		}
		for (const auto& Pair : Membership)
		{
			const FPrimitiveSceneInfo* Primitive = Pair.Key;
			const FPrimitiveSceneProxy* Proxy = Primitive->Proxy;
			// Dedicated proxies produce their lilToon material batches dynamically.
			const auto* Toon = lilToon::SceneProxy::TryGet(Proxy);
			if (!Toon && Primitive->StaticMeshes.Num())
			{
				const FDesiredLODLevel LOD = Proxy->GetDesiredLODLevel_RenderThread(&Camera);
				const int32 DesiredLOD = LOD.IsFixed() ? LOD.LOD : 0;
				for (const auto& Mesh : Primitive->StaticMeshes)
				{
					if (!Mesh.CastShadow || Mesh.LODIndex != DesiredLOD) continue;
					for (int32 I = 0; I < Faces.Num(); ++I)
						if (Pair.Value & (1u << I)) Draws[I].Add({&Mesh, Proxy, Mesh.Id});
				}
			}
			else
			{
				// Collector outputs stay keyed by face; only the views handed to UE proxies change.
				if (!Toon && StandardViews.IsEmpty())
					for (const auto& Face : Faces) StandardViews.Add(CreateCasterGatherView(GraphBuilder, Camera, Face));
				Collector.SetPrimitive(Proxy, FHitProxyId());
				Proxy->GetDynamicMeshElements(Toon ? Views : StandardViews, *Camera.Family, Pair.Value, Collector);
			}
		}
		Collector.Finish();
		VertexBuffer.Commit(); IndexBuffer.Commit(); ReadBuffer.Commit(Cmd);
		for (int32 I = 0; I < Faces.Num(); ++I)
		{
			Faces[I].View->DynamicPrimitiveCollector.Commit();
			for (const auto& Mesh : DynamicMeshes[I])
			{
				if (!Mesh.Mesh || !Mesh.Mesh->CastShadow) continue;
				if (Mesh.Mesh->Elements.ContainsByPredicate([](const FMeshBatchElement& E)
					{ return E.PrimitiveIdMode == PrimID_DynamicPrimitiveShaderData; }))
				{
					INC_DWORD_STAT(STAT_lilShadowExcluded);
					continue; // This late plugin pass cannot upload new GPU Scene dynamic IDs.
				}
				Draws[I].Add({Mesh.Mesh, Mesh.PrimitiveSceneProxy, INDEX_NONE});
			}
		}
	}
	~FShadowCollector() { ReadBuffer.ReleaseResource(); }
};

void AddCorners(const FViewInfo& View, double Near, double Far, TArray<FVector>& Out)
{
	FViewMatrices Matrices = View.ViewMatrices;
	Matrices.HackRemoveTemporalAAProjectionJitter();
	for (double Depth : {Near, Far}) for (double Y : {-1.0, 1.0}) for (double X : {-1.0, 1.0})
	{
		const FVector4 P = Matrices.GetClipToView().TransformFVector4(FVector4(X,Y,1,1));
		FVector Position = FVector(P) / P.W;
		if (View.IsPerspectiveProjection()) Position *= Depth / FMath::Max(Position.Z, 1.e-6);
		else Position.Z = Depth;
		Out.Add(Matrices.GetViewToWorld().TransformPosition(Position));
	}
}

void CreateFaceView(FRDGBuilder& GraphBuilder, const FViewInfo& Camera, const FVector& HeadOrigin,
	FFace& Face, const FMatrix& Projection)
{
	FSceneViewInitOptions Options;
	Options.ViewFamily = Camera.Family;
	Options.ViewOrigin = Face.Origin;
	Options.ViewRotationMatrix = LightRotation(Face.Direction);
	Options.ProjectionMatrix = Projection;
	Options.SetViewRectangle(Face.Rect);
	Face.View = GraphBuilder.AllocObject<FViewInfo>(Options);
	FViewInfo& Shadow = *Face.View;
	Shadow.ViewRect = Face.Rect;
	Shadow.ShaderMap = Camera.ShaderMap;
	Shadow.CachedViewUniformShaderParameters = MakeUnique<FViewUniformShaderParameters>(*Camera.CachedViewUniformShaderParameters);
	FBox Volumes[TVC_MAX];
	Shadow.SetupUniformBufferParameters(Shadow.ViewMatrices, Shadow.ViewMatrices, Volumes, TVC_MAX, *Shadow.CachedViewUniformShaderParameters);
	Shadow.SetupCommonViewUniformBufferParameters(*Shadow.CachedViewUniformShaderParameters, Face.Extent, 1,
		Shadow.ViewRect, Shadow.ViewMatrices, Shadow.ViewMatrices);
	const FDFVector3 Head(HeadOrigin);
	Shadow.CachedViewUniformShaderParameters->ViewOriginHigh = Head.High;
	Shadow.CachedViewUniformShaderParameters->ViewOriginLow = Head.Low;
	Shadow.CachedViewUniformShaderParameters->TranslatedWorldCameraOrigin = FVector3f(HeadOrigin + Shadow.ViewMatrices.GetPreViewTranslation());
	Shadow.ViewUniformBuffer = TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(
		*Shadow.CachedViewUniformShaderParameters, UniformBuffer_SingleFrame);
	Face.WorldToClip = Shadow.ViewMatrices.GetWorldToClip();
	GetViewFrustumBounds(Face.Frustum, Face.WorldToClip, true);
	Shadow.SetDynamicMeshElementsShadowCullFrustum(&Face.Frustum);
}

bool EligibleLight(const FLightSceneProxy* Light, const FlilToonLightShadowSettings& Override, uint32 Channels)
{
	return Light && Light->CastsDynamicShadow() && Override.Mode != ElilToonLightShadowMode::Disabled &&
		Override.Strength > 0 && (Light->GetLightingChannelMask() & Channels) != 0;
}

// UE shadows a Rect light as a one-pass point light from its centre
// (FRectLightSceneProxy::GetWholeSceneProjectedShadowInitializer), so a Rect
// light takes the Point cube and its budget.
bool UseslilToonShadowMapCube(const FLightSceneProxy* Light)
{
	return Light->GetLightType() == LightType_Point || Light->GetLightType() == LightType_Rect;
}

struct FHistory { TArray<FLightComponentId> Lights; uint32 Frame = 0; };
TMap<uint32, FHistory> LocalHistory;

bool IslilToonShadowMapCaster(const FPrimitiveSceneProxy* Proxy, const FViewInfo& Primary, bool bCastSceneShadows, bool bCountExcluded)
{
	if (!Proxy || !Proxy->CastsDynamicShadow() || !Proxy->IsShadowCast(&Primary)) return false;
	if (Proxy->IsNaniteMesh())
	{
		if (bCountExcluded) { INC_DWORD_STAT(STAT_lilShadowExcluded); } // empty without stats (Shipping)
		return false;
	}
	if (const auto* Toon = lilToon::SceneProxy::TryGet(Proxy))
		if (!bCastSceneShadows || !Toon->CastslilToonSceneShadow()) return false;
	return true;
}

// Character tiles sit under the cascade tiles in the directional atlas. The tile count is
// rounded up to 1/2/4/8 so the transient atlas takes only a few distinct sizes.
struct FlilToonDirectionalAtlasLayout
{
	FIntPoint Extent = FIntPoint::ZeroValue;
	FIntPoint Region = FIntPoint::ZeroValue;
	int32 RegionY = 0;
	int32 Columns = 1;
	FIntPoint CharacterOrigin(int32 Slot, int32 Resolution) const
	{ return FIntPoint((Slot % Columns) * Resolution, RegionY + (Slot / Columns) * Resolution); }
};

// Base is what the atlas holds above the tiles: lilToon's cascades, or the local-light faces
// when the main light's scene shadow comes from the engine.
FlilToonDirectionalAtlasLayout ComputelilToonCharacterAtlasLayout(const FlilToonShadowMapSettings& Settings, FIntPoint Base, int32 Tiles)
{
	FlilToonDirectionalAtlasLayout Layout;
	Layout.Extent = Base;
	Layout.RegionY = Layout.Extent.Y;
	if (Tiles <= 0) return Layout;
	const int32 Resolution = Settings.CharacterResolution;
	const int32 Allocated = int32(FMath::RoundUpToPowerOfTwo(uint32(Tiles)));
	// When no base faces share the atlas (e.g. engine VSM local lights with zero own local faces),
	// pack character tiles into a compact near-square power-of-two grid instead of reserving empty rows.
	int32 Columns = Base.X > 0
		? FMath::Clamp(Layout.Extent.X / Resolution, 1, Allocated)
		: (Allocated <= 1 ? 1 : Allocated <= 4 ? 2 : 4);
	while (Columns < Allocated && Layout.Extent.Y + FMath::DivideAndRoundUp(Allocated, Columns) * Resolution > int32(GetMax2DTextureDimension()))
		Columns *= 2;
	Layout.Columns = Columns;
	Layout.Region = FIntPoint(Columns * Resolution, FMath::DivideAndRoundUp(Allocated, Columns) * Resolution);
	Layout.Extent = FIntPoint(FMath::Max(Layout.Extent.X, Layout.Region.X), Layout.Extent.Y + Layout.Region.Y);
	return Layout;
}

struct FlilToonCharacterTile
{
	uint32 Key = 0;
	FVector Center = FVector::ZeroVector;
	FVector LightCenter = FVector::ZeroVector;
	FVector LightHalfExtent = FVector::ZeroVector;
	double Radius = 0;
	double Distance = 0;
	float Weight = 1;
	float Score = 0;
	float NormalBias = 0;
	float DepthBias = 0;
	int32 RadiusStep = 0;
	TArray<const FPrimitiveSceneInfo*, TInlineAllocator<16>> Members;
};

// Extent steps are 2^(1/8). A tile keeps its previous step until the bounds fall two steps
// below it, so animation that breathes the bounds does not rescale the tile every frame.
struct FlilToonCharacterHistory { TMap<uint32, FIntVector> ExtentSteps; uint32 Frame = 0; };
TMap<uint32, FlilToonCharacterHistory> lilToonCharacterTileHistory;
constexpr double lilToonCharacterTileMaxRadius = 500.0;

// FScene::GetPrimitiveSceneInfo is final but not exported: call it through the interface.
TArray<FlilToonCharacterTile> SelectlilToonCharacterTiles(const FSceneInterface& Scene, const FViewInfo& Primary,
	TConstArrayView<const FViewInfo*> Eyes, const FVector& Head, const FVector& Direction, uint32 LightChannels,
	TConstArrayView<FBoxSphereBounds> Receivers, const FlilToonShadowMapSettings& Settings, bool bCastSceneShadows,
	FlilToonCharacterHistory* History, int32& OutCandidates)
{
	TArray<FlilToonCharacterTile> Tiles;
	const FMatrix Rotation = LightRotation(Direction);
	const double FadeStart = Settings.CharacterDistance * 0.9;
	for (const auto& Entry : UlilToonCharacterShadowComponent::GetSceneCharacters(&Scene))
	{
		FlilToonCharacterTile Tile;
		FBox Box(ForceInit);
		FBox LightBox(ForceInit);
		for (const FPrimitiveComponentId Id : Entry.Members)
		{
			const FPrimitiveSceneInfo* Info = Scene.GetPrimitiveSceneInfo(Id);
			const FPrimitiveSceneProxy* Proxy = Info ? Info->Proxy : nullptr;
			if (!IslilToonShadowMapCaster(Proxy, Primary, bCastSceneShadows, false) ||
				!(Proxy->GetLightingChannelMask() & LightChannels)) continue;
			Tile.Members.Add(Info);
			const FBox MemberBox = Proxy->GetBounds().GetBox();
			Box += MemberBox;
			// Project each member's 8 box corners into light space for a tight anisotropic tile fit.
			const FVector Min = MemberBox.Min, Max = MemberBox.Max;
			for (int32 C = 0; C < 8; ++C)
			{
				const FVector Corner((C & 1) ? Max.X : Min.X, (C & 2) ? Max.Y : Min.Y, (C & 4) ? Max.Z : Min.Z);
				LightBox += Rotation.TransformVector(Corner);
			}
		}
		if (Tile.Members.IsEmpty() || !Box.IsValid || !LightBox.IsValid) continue;
		Tile.Key = Entry.Key;
		Tile.Center = Box.GetCenter();
		// Keep full bounding-box sphere radius so EngineCharacterSkip never leaks coarse VSM/CSM self-shadows onto extremities.
		Tile.Radius = Box.GetExtent().Size() * Entry.BoundsScale;
		Tile.LightCenter = LightBox.GetCenter();
		const FVector RawLightHalf = LightBox.GetExtent() * Entry.BoundsScale;
		// Cap projection aspect ratio to 2:1 so anisotropic texels do not stretch PCF into directional streaks.
		const double RawX = FMath::Clamp(RawLightHalf.X, 1.0, Tile.Radius);
		const double RawY = FMath::Clamp(RawLightHalf.Y, 1.0, Tile.Radius);
		const double MinHalfXY = FMath::Max(RawX, RawY) * 0.5;
		Tile.LightHalfExtent = FVector(
			FMath::Max(RawX, MinHalfXY),
			FMath::Max(RawY, MinHalfXY),
			FMath::Clamp(RawLightHalf.Z, 1.0, Tile.Radius));
		// A stray far-away member would spread one tile over the whole scene.
		if (!(Tile.Radius > 0.0) || Tile.Radius > lilToonCharacterTileMaxRadius) continue;
		Tile.Distance = FVector::Distance(Tile.Center, Head);
		Tile.Weight = float(FMath::Clamp((Settings.CharacterDistance - Tile.Distance) / (Settings.CharacterDistance - FadeStart), 0.0, 1.0));
		if (Tile.Weight <= 0.0f) continue;
		// The tile matters only when some visible lilToon receiver lies in its light-space
		// footprint and not wholly on the light side; this also keeps off-screen casters.
		bool bRelevant = false;
		for (const auto& Receiver : Receivers)
		{
			const FVector D = Rotation.TransformVector(Receiver.Origin - Tile.Center);
			const double Reach = Tile.Radius + Receiver.SphereRadius;
			if (D.X * D.X + D.Y * D.Y < Reach * Reach && D.Z > -Reach) { bRelevant = true; break; }
		}
		if (!bRelevant) continue;
		++OutCandidates;
		bool bInView = false;
		const float ViewRadius = float(Tile.Radius);
		for (const auto* Eye : Eyes) bInView |= Eye->ViewFrustum.IntersectSphere(Tile.Center, ViewRadius);
		const bool bHadTile = History && History->ExtentSteps.Contains(Tile.Key);
		Tile.Score = float(Entry.Priority * Tile.Radius / FMath::Max(Tile.Distance, Tile.Radius)) *
			(bHadTile ? 1.2f : 1.0f) * (bInView ? 1.0f : 0.5f);
		Tile.NormalBias = Entry.NormalBias >= 0 ? Entry.NormalBias : Settings.CharacterNormalBias;
		Tile.DepthBias = Entry.DepthBias >= 0 ? Entry.DepthBias : Settings.CharacterDepthBias;
		Tiles.Add(MoveTemp(Tile));
	}
	Tiles.Sort([](const FlilToonCharacterTile& A, const FlilToonCharacterTile& B)
	{ return A.Score != B.Score ? A.Score > B.Score : A.Key < B.Key; });
	if (Tiles.Num() > Settings.MaxCharacters) Tiles.SetNum(Settings.MaxCharacters);
	TMap<uint32, FIntVector> Steps;
	auto QuantizeStep = [](double Value, int32 Previous, bool bHasPrev)
	{
		int32 Step = FMath::CeilToInt32(FMath::Log2(FMath::Max(Value, 1.0)) * 8.0);
		if (bHasPrev && Step <= Previous && Step >= Previous - 2) Step = Previous;
		return Step;
	};
	for (auto& Tile : Tiles)
	{
		const FIntVector* Prev = History ? History->ExtentSteps.Find(Tile.Key) : nullptr;
		const int32 StepR = QuantizeStep(Tile.Radius, Prev ? Prev->X : 0, Prev != nullptr);
		const int32 StepX = QuantizeStep(Tile.LightHalfExtent.X, Prev ? Prev->Y : 0, Prev != nullptr);
		const int32 StepY = QuantizeStep(Tile.LightHalfExtent.Y, Prev ? Prev->Z : 0, Prev != nullptr);
		Tile.RadiusStep = StepR;
		Tile.Radius = FMath::Pow(2.0, StepR / 8.0);
		Tile.LightHalfExtent.X = FMath::Pow(2.0, StepX / 8.0);
		Tile.LightHalfExtent.Y = FMath::Pow(2.0, StepY / 8.0);
		Steps.Add(Tile.Key, FIntVector(StepR, StepX, StepY));
	}
	if (History) History->ExtentSteps = MoveTemp(Steps);
	return Tiles;
}
}

TUniformBufferRef<FlilToonShadowMapUniform> CreatelilToonShadowMapUniform(
	FRDGBuilder& GraphBuilder, const FlilToonShadowMapResources* Resources)
{
	FlilToonShadowMapUniform P = Resources ? Resources->Parameters : FlilToonShadowMapUniform{};
	P.ComparisonSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp, 0, 1, 0, SCF_Less>::GetRHI();
	return TUniformBufferRef<FlilToonShadowMapUniform>::CreateUniformBufferImmediate(P, UniformBuffer_SingleFrame);
}

void AddlilToonShadowMapPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context)
{
	const bool bNormalShadows = Context.ShadowBackend.ActiveBackend == ElilToonSceneShadowMode::ShadowMap;
	const auto& Global = GetlilToonRendererSettingsSnapshot_RenderThread();
	const bool bExport = ShouldExportlilToonShadowAttenuation(View) && Resources.SceneDepth && Global.SceneShadowStrength > 0 &&
		(Context.HasAnyPass() || Global.ShadowAttenuationExportMode == ElilToonShadowAttenuationExportMode::FullScreen);
	if ((!bNormalShadows && !bExport) || Resources.ReferenceShadowAtlas ||
		!View.Family->EngineShowFlags.DynamicShadows || !GPixelFormats[PF_ShadowDepth].Supported) return;
	SCOPE_CYCLE_COUNTER(STAT_lilShadowCollect);
	SET_DWORD_STAT(STAT_lilShadowExcluded, 0);
	const FViewInfo* Primary = View.GetPrimaryView();
	if (!Primary) Primary = &View;
	auto& Groups = GraphBuilder.Blackboard.GetOrCreate<FlilToonShadowMapGraph>().Groups;
	if (const auto* Existing = Groups.Find(Primary)) { Resources.ShadowMap = *Existing; return; }
	FScene* Scene = View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
	if (!Scene || !View.CachedViewUniformShaderParameters) return;
	RDG_EVENT_SCOPE_STAT(GraphBuilder, lilShadowMaps, "lilToon Shadow Maps");
	CSV_SCOPED_TIMING_STAT(lilToonShadowMap, Prepare);
	const auto& Settings = Global.ShadowMap;
	const auto Overrides = UlilToonLightShadowSettingsComponent::GetSceneSettings(Scene);
	TArray<const FViewInfo*> Eyes = {Primary};
	if (const FViewInfo* Eye = Primary->GetInstancedView()) Eyes.AddUnique(Eye);
	// Separate stereo passes may not bind an InstancedView uniform buffer.
	for (const FSceneView* FamilyView : View.Family->Views)
	{
		const auto* Eye = static_cast<const FViewInfo*>(FamilyView);
		if (Eye != Primary && Eye->GetPrimaryView() == Primary) Eyes.AddUnique(Eye);
	}
	FVector Head = FVector::ZeroVector;
	for (const auto* Eye : Eyes) Head += Eye->ViewMatrices.GetViewOrigin();
	Head /= Eyes.Num();
	FBox ReceiverBounds(ForceInit);
	uint32 ReceiverChannels = 0;
	bool bHasFurReceiver = false;
	TSet<const FPrimitiveSceneProxy*> ReceiverProxies;
	TArray<FBoxSphereBounds> ReceiverSpheres;
	for (const auto* Eye : Eyes)
	{
		const auto* EyeContext = Eye == &View ? &Context : CreatelilToonViewRenderContext(GraphBuilder, *Eye);
		if (!EyeContext) continue;
		for (const auto& Mesh : EyeContext->ResolvedMeshes)
		{
			if (!Mesh.Mesh.SceneProxy->ReceiveslilToonSceneShadow() || Mesh.Mesh.Descriptor->bInvisible) continue;
			const auto* Proxy = Mesh.Mesh.PrimitiveSceneProxy;
			ReceiverBounds += Proxy->GetBounds().GetBox();
			ReceiverChannels |= Proxy->GetLightingChannelMask();
			bHasFurReceiver |= (Mesh.BucketMask & (GetlilToonViewPassBucketBit(ElilToonViewPassBucket::FurPre) |
				GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Fur))) != 0u;
			bool bKnownReceiver = false;
			ReceiverProxies.Add(Proxy, &bKnownReceiver);
			if (!bKnownReceiver) ReceiverSpheres.Add(Proxy->GetBounds());
		}
	}
	if (!bExport && (!ReceiverBounds.IsValid || !ReceiverChannels)) return;
	auto* Maps = GraphBuilder.AllocObject<FlilToonShadowMapResources>();
	Groups.Add(Primary, Maps);
	Resources.ShadowMap = Maps;
	auto& P = Maps->Parameters;
	const FDFVector3 Origin(Head);
	P.OriginHigh = Origin.High; P.OriginLow = Origin.Low;
	P.CameraForward = FVector3f(Primary->GetViewDirection());
	P.Controls = FVector4f(0,0,Settings.Distance,0.1f);
	P.MainControls = FVector4f(0,Settings.Distance,0.1f,0);
	// FVector4f defaults W to 1; W is the engine shadow kind here, so mark every light as none.
	for (FVector4f& Engine : P.EngineLocalLights) Engine = FVector4f(0, 0, 0, 0);
	P.DebugMode = FMath::Clamp(CVarShadowMapDebug.GetValueOnRenderThread(), 0, 7);
	TArray<FFace>* FaceStorage = GraphBuilder.AllocObject<TArray<FFace>>();
	auto& Faces = *FaceStorage;
	Faces.Reserve(lilToon::ShadowMap::MaxFaces); // FViewInfo retains pointers to the face frustum.
	const auto& Lights = Context.LightParameters;
	const FLightSceneProxy* Main = Lights.MainSceneLight;
	const auto MainSettings = Main ? Overrides.FindRef(Main->GetLightComponentId()) : FlilToonLightShadowSettings();
	const bool bMainShadows = EligibleLight(Main, MainSettings, bExport ? 0x7u : ReceiverChannels);
	const uint32 ViewKey = Primary->State ? Primary->State->GetViewKey() : 0;
	// The engine's shadow already holds every caster of the light. Its atlas has no room for
	// lilToon's tiles, so they go to the local atlas there.
	FlilToonEngineCascades EngineCascades;
	const bool bEngineCascades = bNormalShadows && bMainShadows && Context.ShadowBackend.bEngineDirectionalCascades &&
		GatherlilToonEngineCascades(*Primary, Main, EngineCascades);
	// A virtual shadow map is looked up where the material shades; nothing renders for the main light.
	const int32 EngineVirtualId = View.ForwardLightingResources.ForwardLightUniformParameters ?
		View.ForwardLightingResources.ForwardLightUniformParameters->DirectionalLightVSM : INDEX_NONE;
	const bool bEngineVirtual = bNormalShadows && bMainShadows && !bEngineCascades &&
		Context.ShadowBackend.bEngineDirectionalVirtual && EngineVirtualId != INDEX_NONE;
	const bool bEngineMain = bEngineCascades || bEngineVirtual;
	// Characters are chosen first: their tiles extend the directional atlas the cascades are laid out in.
	const int32 CharacterMode = FMath::Clamp(CVarShadowMapCharacters.GetValueOnRenderThread(), 0, 2);
	TArray<FlilToonCharacterTile> CharacterTiles;
	int32 CharacterCandidates = 0;
	if (bNormalShadows && bMainShadows && CharacterMode > 0 && Settings.MaxCharacters > 0)
	{
		if (lilToonCharacterTileHistory.Num() > 256) lilToonCharacterTileHistory.Reset();
		FlilToonCharacterHistory* CharacterState = ViewKey ? &lilToonCharacterTileHistory.FindOrAdd(ViewKey) : nullptr;
		if (CharacterState && View.Family->FrameNumber - CharacterState->Frame > 120) CharacterState->ExtentSteps.Reset();
		if (CharacterState) CharacterState->Frame = View.Family->FrameNumber;
		CharacterTiles = SelectlilToonCharacterTiles(*Scene, *Primary, Eyes, Head, -FVector(Lights.MainLightDirection),
			Main->GetLightingChannelMask(), ReceiverSpheres, Settings, Global.bCastSceneShadows, CharacterState, CharacterCandidates);
	}
	const FIntPoint OwnCascadeExtent(Settings.CascadeResolution * (Settings.CascadeCount > 1 ? 2 : 1),
		Settings.CascadeResolution * (Settings.CascadeCount > 2 ? 2 : 1));
	FlilToonDirectionalAtlasLayout Layout = bEngineMain
		? FlilToonDirectionalAtlasLayout{}
		: ComputelilToonCharacterAtlasLayout(Settings, OwnCascadeExtent, CharacterTiles.Num());
	const FIntPoint DirectionalExtent = bEngineCascades ? EngineCascades.AtlasExtent : bEngineVirtual ? FIntPoint(1, 1) : Layout.Extent;
	Maps->bEngineVirtual = bEngineVirtual;
	Maps->bCharactersInLocalAtlas = bEngineMain;
	if (bEngineMain) P.CharacterFar = FVector4f(FVector3f(Lights.MainLightDirection), Settings.EngineCharacterSkip);
	P.AtlasInvSize = FVector4f(1.0f / FMath::Max(DirectionalExtent.X, 1), 1.0f / FMath::Max(DirectionalExtent.Y, 1), 1.0f, 1.0f);
	FBox QueryBounds(ForceInit);
	if (bEngineCascades)
	{
		// Describe the engine's cascades as faces 0-3 and sample its atlas in place of lilToon's.
		// Nothing below renders into it.
		const bool Soft = MainSettings.Mode == ElilToonLightShadowMode::Inherit ? Settings.Filter == ElilToonShadowMapFilter::Soft :
			MainSettings.Mode == ElilToonLightShadowMode::Soft;
		const FMatrix ToTranslatedWorld = FTranslationMatrix(Head + Primary->ViewMatrices.GetPreViewTranslation());
		for (int32 I = 0; I < EngineCascades.Count; ++I)
		{
			P.Splits[I] = EngineCascades.SplitFar[I];
			P.Matrices[I] = FMatrix44f(ToTranslatedWorld * EngineCascades.TranslatedWorldToFace[I]);
			P.Tiles[I] = EngineCascades.Tiles[I];
			// The stored depth grows away from the light, so the receiver bias is negative.
			P.FaceControls[I] = FVector4f(-Settings.EngineDepthBias * EngineCascades.WorldTexelSize[I] * EngineCascades.DepthPerUnit[I],
				Soft ? 1.0f : 0.0f, MainSettings.Strength, Main->GetLightingChannelMask());
		}
		P.Controls.X = EngineCascades.Count;
		// Neighbouring engine cascades overlap by the light's own transition, not by lilToon's blend band.
		P.MainControls = FVector4f(1, EngineCascades.SplitFar[EngineCascades.Count - 1], 0, 1);
		Maps->DirectionalAtlas = EngineCascades.Atlas;
		if (CVarShadowMapLog.GetValueOnRenderThread())
			UE_LOG(LoglilToonShadowMap, Display, TEXT("EngineCSM=%d Atlas=%dx%d Far=%.1f Texel0=%.4f"), EngineCascades.Count,
				DirectionalExtent.X, DirectionalExtent.Y, P.MainControls.Y, EngineCascades.WorldTexelSize[0]);
	}
	else if (bEngineVirtual)
	{
		// The engine's virtual shadow map holds every caster of the light, lilToon's included.
		const float Strength = MainSettings.Strength;
		const bool Soft = MainSettings.Mode == ElilToonLightShadowMode::Inherit ? Settings.Filter == ElilToonShadowMapFilter::Soft :
			MainSettings.Mode == ElilToonLightShadowMode::Soft;
		P.FaceControls[0] = FVector4f(0, Soft ? 1.0f : 0.0f, Strength, Main->GetLightingChannelMask());
		P.MainControls = FVector4f(2, Settings.Distance, 0, 1);
		P.EngineVirtual.X = EngineVirtualId;
		if (CVarShadowMapLog.GetValueOnRenderThread())
			UE_LOG(LoglilToonShadowMap, Display, TEXT("EngineVSM=%d"), EngineVirtualId);
	}
	else if (bMainShadows)
	{
		P.Controls.X = Settings.CascadeCount;
		const double Near = FMath::Min<double>(Primary->NearClippingDistance, Settings.Distance * 0.005);
		double Start = FMath::Max(Near, 0.1);
		for (int32 I = 0; I < Settings.CascadeCount; ++I)
		{
			const double End = I == Settings.CascadeCount - 1 ? Settings.Distance : Settings.Distance * Settings.CascadeSplits[I];
			P.Splits[I] = End;
			TArray<FVector> Corners;
			for (const auto* Eye : Eyes) AddCorners(*Eye, Start, End, Corners);
			FVector Center = FVector::ZeroVector;
			for (const auto& C : Corners) Center += C;
			Center /= Corners.Num();
			double Radius = 0;
			for (const auto& C : Corners) Radius = FMath::Max(Radius, FVector::Distance(C, Center));
			Radius = FMath::CeilToDouble(Radius * 16.0) / 16.0;
			FFace& Face = Faces.AddDefaulted_GetRef();
			Face.Index = I; Face.Light = Main; Face.Settings = MainSettings; Face.bDirectional = true;
			Face.Direction = -FVector(Lights.MainLightDirection);
			Face.WorldTexelSize = 2.0 * Radius / (Settings.CascadeResolution - 2 * ShadowMapGuardTexels);
			const FMatrix Rotation = LightRotation(Face.Direction);
			FVector LightCenter = Rotation.TransformVector(Center);
			LightCenter.X = FMath::RoundToDouble(LightCenter.X / Face.WorldTexelSize) * Face.WorldTexelSize;
			LightCenter.Y = FMath::RoundToDouble(LightCenter.Y / Face.WorldTexelSize) * Face.WorldTexelSize;
			Center = Rotation.GetTransposed().TransformVector(LightCenter);
			Face.Origin = Center - Face.Direction * (Radius + Settings.CasterDistance);
			const double Width = Radius + ShadowMapGuardTexels * Face.WorldTexelSize;
			const double Depth = 2.0 * Radius + Settings.CasterDistance + 1.0;
			Face.Extent = DirectionalExtent;
			const FIntPoint Tile((I % 2) * Settings.CascadeResolution, (I / 2) * Settings.CascadeResolution);
			Face.Rect = FIntRect(Tile, Tile + FIntPoint(Settings.CascadeResolution));
			CreateFaceView(GraphBuilder, *Primary, Head, Face, FReversedZOrthoMatrix(Width, Width, 1.0 / Depth, 0));
			for (const auto& C : Corners) { QueryBounds += C; QueryBounds += C - Face.Direction * Settings.CasterDistance; }
			Start = End - (End - (I > 0 ? P.Splits[I-1] : 0.0)) * 0.1;
		}
	}
	struct FCandidate { const FLightSceneProxy* Light; FlilToonLightShadowSettings Settings; int32 AdditionalIndex; float Score; };
	TArray<FCandidate> Candidates;
	if (LocalHistory.Num() > 256) LocalHistory.Reset();
	FHistory* History = bNormalShadows && ViewKey ? &LocalHistory.FindOrAdd(ViewKey) : nullptr;
	if (History && View.Family->FrameNumber - History->Frame > 120) History->Lights.Reset();
	// Lights the engine rendered a shadow for are read from it; the budget below is left to the
	// others. Every virtual shadow map is reachable through one buffer. Depth maps are textures of
	// their own, and the materials bind one atlas (its spot lights) and one cube map.
	const bool bEngineLocal = bNormalShadows && IslilToonEngineLocalShadowRequested();
	const bool bEngineVirtualLocal = bEngineLocal && UseslilToonEngineVirtualShadowMaps(View.GetShaderPlatform());
	struct FEngineMap { const FLightSceneProxy* Light; FlilToonLightShadowSettings Settings; int32 AdditionalIndex; float Score; const FProjectedShadowInfo* Shadow; };
	TArray<FEngineMap> EngineSpots, EngineCubes;
	int32 EngineVirtualCount = 0;
	for (int32 I = 0; bNormalShadows && ReceiverBounds.IsValid && I < Lights.AdditionalSceneLights.Num(); ++I)
	{
		const auto* Light = Lights.AdditionalSceneLights[I];
		if (Light->GetLightType() != LightType_Spot && !UseslilToonShadowMapCube(Light)) continue;
		const auto Override = Overrides.FindRef(Light->GetLightComponentId());
		if (!EligibleLight(Light, Override, ReceiverChannels)) continue;
		const FVector Position = Light->GetOrigin();
		if (ReceiverBounds.ComputeSquaredDistanceToPoint(Position) > FMath::Square(Light->GetRadius())) continue;
		const float Cost = UseslilToonShadowMapCube(Light) ? 6.0f : 1.0f;
		const float Score = Override.Priority * Light->GetColor().GetMax() * FMath::Square(Light->GetRadius()) /
			(FMath::Max(FVector::DistSquared(Position, Head), 100.0) * Cost) *
			(History && History->Lights.Contains(Light->GetLightComponentId()) ? 1.2f : 1.0f);
		const FlilToonEngineLocalShadow Engine = bEngineLocal && I < 32 ? FindlilToonEngineLocalShadow(*Primary, Light) : FlilToonEngineLocalShadow();
		if (Engine.Kind == FlilToonEngineLocalShadow::EKind::VirtualShadowMap && bEngineVirtualLocal)
		{
			P.EngineLocalLights[I] = FVector4f(Engine.VirtualShadowMapId, Override.Strength, Light->GetLightingChannelMask(), 1);
			++EngineVirtualCount;
			continue;
		}
		if (Engine.Kind == FlilToonEngineLocalShadow::EKind::Spot) { EngineSpots.Add({Light, Override, I, Score, Engine.Shadow}); continue; }
		if (Engine.Kind == FlilToonEngineLocalShadow::EKind::Cube) { EngineCubes.Add({Light, Override, I, Score, Engine.Shadow}); continue; }
		Candidates.Add({Light, Override, I, Score});
	}
	auto ByScore = [](const FEngineMap& A, const FEngineMap& B)
	{ return A.Score != B.Score ? A.Score > B.Score : A.Light->GetLightComponentId() < B.Light->GetLightComponentId(); };
	EngineSpots.Sort(ByScore);
	EngineCubes.Sort(ByScore);
	// The atlas of the strongest spot light, with every other spot light in it.
	int32 EngineSpotCount = 0;
	const IPooledRenderTarget* SpotAtlas = EngineSpots.Num() ? EngineSpots[0].Shadow->RenderTargets.DepthTarget : nullptr;
	for (const FEngineMap& Spot : EngineSpots)
	{
		const FProjectedShadowInfo& Shadow = *Spot.Shadow;
		if (Shadow.RenderTargets.DepthTarget != SpotAtlas || EngineSpotCount >= lilToon::ShadowMap::MaxEngineSpots)
		{
			Candidates.Add({Spot.Light, Spot.Settings, Spot.AdditionalIndex, Spot.Score});
			continue;
		}
		const FIntPoint AtlasSize = SpotAtlas->GetDesc().Extent;
		const FIntRect Rect = Shadow.GetOuterViewRect();
		const int32 Slot = EngineSpotCount++;
		// Relative to Origin -> the light's shadow space -> the clip space its depth was drawn in.
		P.EngineSpotMatrices[Slot] = FMatrix44f(FTranslationMatrix(Head + Shadow.PreShadowTranslation) * FMatrix(Shadow.TranslatedWorldToClipOuterMatrix));
		P.EngineSpotTiles[Slot] = FVector4f(float(Rect.Width()) / AtlasSize.X, float(Rect.Height()) / AtlasSize.Y,
			float(Rect.Min.X) / AtlasSize.X, float(Rect.Min.Y) / AtlasSize.Y);
		P.EngineSpotControls[Slot] = FVector4f(Shadow.InvMaxSubjectDepth, Settings.EngineDepthBias / FMath::Max(Shadow.ResolutionX, 1u),
			1.0f / FMath::Max(AtlasSize.X, 1), 1.0f / FMath::Max(AtlasSize.Y, 1));
		P.EngineLocalLights[Spot.AdditionalIndex] = FVector4f(Slot, Spot.Settings.Strength, Spot.Light->GetLightingChannelMask(), 2);
	}
	if (EngineSpotCount) Maps->EngineSpotAtlas = GraphBuilder.RegisterExternalTexture(TRefCountPtr<IPooledRenderTarget>(const_cast<IPooledRenderTarget*>(SpotAtlas)));
	// The strongest point or rect light's cube map.
	for (int32 C = 0; C < EngineCubes.Num(); ++C)
	{
		const FEngineMap& Cube = EngineCubes[C];
		const FProjectedShadowInfo& Shadow = *Cube.Shadow;
		if (C > 0 || Shadow.OnePassShadowViewProjectionMatrices.Num() < 6)
		{
			Candidates.Add({Cube.Light, Cube.Settings, Cube.AdditionalIndex, Cube.Score});
			continue;
		}
		// The values the engine's CubemapHardwarePCF takes: light-relative face matrices, the light
		// position in the same space as the receiver, and the shadow's own biases.
		for (int32 Face = 0; Face < 6; ++Face) P.EngineCubeMatrices[Face] = FMatrix44f(Shadow.OnePassShadowViewProjectionMatrices[Face]);
		P.EngineCube = FVector4f(FVector3f(Cube.Light->GetOrigin() - Head), 1.0f / FMath::Max(Cube.Light->GetRadius(), 1.0f));
		P.EngineCubeControls = FVector4f(Shadow.GetShaderDepthBias(), Shadow.GetShaderSlopeDepthBias(),
			Shadow.GetShaderMaxSlopeDepthBias(), 1.0f / FMath::Max(Shadow.ResolutionX, 1u));
		P.EngineLocalLights[Cube.AdditionalIndex] = FVector4f(0, Cube.Settings.Strength, Cube.Light->GetLightingChannelMask(), 3);
		Maps->EngineCube = GraphBuilder.RegisterExternalTexture(TRefCountPtr<IPooledRenderTarget>(Shadow.RenderTargets.DepthTarget));
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{ return A.Score != B.Score ? A.Score > B.Score : A.Light->GetLightComponentId() < B.Light->GetLightComponentId(); });
	// MegaLights shadows its lights by tracing the ray tracing scene and renders no shadow map for
	// them. Base and Outline trace the same scene for those lights (source 4). Fur has no ray query,
	// so a view with fur keeps the faces for the lights the budget holds and traces the rest.
	int32 RayTracedCount = 0;
	const int32 LocalRayTracing = Lights.bTraceLocalShadows ? GetlilToonLocalRayTracingMode() : 0;
	const auto IsRayTracedLight = [&](const FCandidate& Candidate)
	{
		return LocalRayTracing > 0 &&
			IslilToonLightRayTracedByMegaLights(*Primary, *Candidate.Light) &&
			lilToon::Renderer::Internal::DoesCastRayTracedShadowSettingAllowlilToonRayTracing(Candidate.Light->CastsRaytracedShadow());
	};
	const auto TraceLight = [&](const FCandidate& Candidate)
	{
		P.EngineLocalLights[Candidate.AdditionalIndex] = FVector4f(0, Candidate.Settings.Strength, Candidate.Light->GetLightingChannelMask(), 4);
		++RayTracedCount;
	};
	if (LocalRayTracing > 1 && !bHasFurReceiver)
	{
		Candidates.RemoveAll([&](const FCandidate& Candidate)
		{
			if (!IsRayTracedLight(Candidate)) return false;
			TraceLight(Candidate);
			return true;
		});
	}
	if (History) { History->Lights.Reset(); History->Frame = View.Family->FrameNumber; }
	struct FSelectedLocalLight
	{
		const FLightSceneProxy* Light = nullptr;
		FlilToonLightShadowSettings Settings;
		int32 AdditionalIndex = 0;
		int32 FaceOffset = 0;
		int32 FaceCount = 0;
		double Near = 0.0;
		double Far = 0.0;
		double Tangent = 1.0;
		bool bPoint = false;
	};
	TArray<FSelectedLocalLight, TInlineAllocator<4>> SelectedLocalLights;
	int32 UsedLocalFaces = 0, UsedLights = 0;
	bool HasPoint = false;
	for (const auto& Candidate : Candidates)
	{
		const auto* Light = Candidate.Light;
		const bool Point = UseslilToonShadowMapCube(Light);
		const int32 Count = Point ? 6 : 1;
		if (UsedLights >= Settings.MaxLocalLights || UsedLocalFaces + Count > Settings.MaxLocalFaces || (Point && HasPoint))
		{
			if (IsRayTracedLight(Candidate)) TraceLight(Candidate);
			continue;
		}
		const double Near = Candidate.Settings.NearPlane;
		const double Far = Light->GetRadius();
		if (Near >= Far) continue;
		FLightRenderParameters LightParams; Light->GetLightShaderParameters(LightParams);
		const double Tangent = Point ? 1.0 : FMath::Tan(FMath::Acos(FMath::Clamp<double>(LightParams.SpotAngles.X, 0.001, 0.99999)));
		SelectedLocalLights.Add({Light, Candidate.Settings, Candidate.AdditionalIndex, UsedLocalFaces, Count, Near, Far, Tangent, Point});
		UsedLocalFaces += Count;
		HasPoint |= Point;
		++UsedLights;
		if (History) History->Lights.Add(Light->GetLightComponentId());
	}
	// Size the local atlas to the actual faces used (power-of-two columns/rows for RDG pool stability)
	// so engine VSM scenes with zero own local faces do not reserve an empty 4x2 local-face block.
	const FIntPoint LocalFaceExtent = UsedLocalFaces <= 0 ? FIntPoint::ZeroValue
		: FIntPoint(
			Settings.LocalResolution * (UsedLocalFaces == 1 ? 1 : UsedLocalFaces == 2 ? 2 : 4),
			Settings.LocalResolution * (UsedLocalFaces > 4 ? 2 : 1));
	if (bEngineMain)
	{
		Layout = ComputelilToonCharacterAtlasLayout(Settings, LocalFaceExtent, CharacterTiles.Num());
	}
	const FIntPoint LocalExtent = bEngineMain ? Layout.Extent : LocalFaceExtent;
	P.AtlasInvSize = FVector4f(
		1.0f / FMath::Max(DirectionalExtent.X, 1),
		1.0f / FMath::Max(DirectionalExtent.Y, 1),
		1.0f / FMath::Max(LocalExtent.X, 1),
		1.0f / FMath::Max(LocalExtent.Y, 1));
	const FVector CubeDirections[6] = {FVector(1,0,0),FVector(-1,0,0),FVector(0,1,0),FVector(0,-1,0),FVector(0,0,1),FVector(0,0,-1)};
	const double GuardScale = double(Settings.LocalResolution) / (Settings.LocalResolution - 2 * LocalShadowGuardTexels);
	for (int32 LightSlot = 0; LightSlot < SelectedLocalLights.Num(); ++LightSlot)
	{
		const auto& Selected = SelectedLocalLights[LightSlot];
		const auto* Light = Selected.Light;
		const float LocalTexelScale = float(2.0 * Selected.Tangent / (Settings.LocalResolution - 2 * LocalShadowGuardTexels));
		P.LocalIndices[Selected.AdditionalIndex / 4][Selected.AdditionalIndex % 4] = LightSlot + 1;
		P.LocalLights[LightSlot] = FVector4f(Selected.AdditionalIndex, 4 + Selected.FaceOffset, Selected.FaceCount, Selected.Near);
		P.LocalPositions[LightSlot] = FVector4f(FVector3f(Light->GetOrigin() - Head), LocalTexelScale);
		for (int32 I = 0; I < Selected.FaceCount; ++I)
		{
			const int32 FaceSlot = Selected.FaceOffset + I;
			FFace& Face = Faces.AddDefaulted_GetRef();
			Face.Index = 4 + FaceSlot; Face.Light = Light; Face.Settings = Selected.Settings;
			Face.bPoint = Selected.bPoint; Face.Origin = Light->GetOrigin();
			Face.Direction = Selected.bPoint ? CubeDirections[I] : Light->GetDirection();
			Face.Extent = LocalExtent;
			const FIntPoint Tile((FaceSlot % 4) * Settings.LocalResolution, (FaceSlot / 4) * Settings.LocalResolution);
			Face.Rect = FIntRect(Tile, Tile + FIntPoint(Settings.LocalResolution));
			// Perspective normal bias scales with view-space depth in the caster shader.
			Face.WorldTexelSize = LocalTexelScale;
			CreateFaceView(GraphBuilder, *Primary, Head, Face, FReversedZPerspectiveMatrix(FMath::Atan(Selected.Tangent * GuardScale), 1.0, 1.0, Selected.Near, Selected.Far));
		}
		QueryBounds += FBox(Light->GetOrigin() - FVector(Selected.Far), Light->GetOrigin() + FVector(Selected.Far));
	}
	P.Controls.Y = UsedLights;
	P.EngineVirtual.Y = EngineVirtualCount + EngineSpotCount + (Maps->EngineCube ? 1 : 0) + RayTracedCount;
	P.EngineVirtual.Z = Settings.Filter == ElilToonShadowMapFilter::Soft ? 1.0f : 0.0f;
	if (P.EngineVirtual.Y > 0 && CVarShadowMapLog.GetValueOnRenderThread())
		UE_LOG(LoglilToonShadowMap, Display, TEXT("EngineLocal VSM=%d Spot=%d Cube=%d Ray=%d"), EngineVirtualCount, EngineSpotCount, Maps->EngineCube ? 1 : 0, RayTracedCount);
	if (Faces.IsEmpty() && CharacterTiles.IsEmpty()) return;
	// Characters fully inside CharacterDistance leave the cascades to the environment. Those in
	// the fade band draw into both, so the switch at the outer edge stays continuous.
	TSet<const FPrimitiveSceneInfo*> CascadeExcluded;
	for (const auto& Tile : CharacterTiles)
		if (Tile.Weight >= 1.0f)
			for (const auto* Member : Tile.Members) CascadeExcluded.Add(Member);
	if (QueryBounds.IsValid) Scene->PrimitiveOctree.FindElementsWithBoundsTest(FBoxCenterAndExtent(QueryBounds.GetCenter(), QueryBounds.GetExtent()),
		[&](const FPrimitiveSceneInfoCompact& Entry)
	{
		const auto* Proxy = Entry.Proxy;
		if (!IslilToonShadowMapCaster(Proxy, *Primary, Global.bCastSceneShadows, true)) return;
		const bool bCharacter = CascadeExcluded.Contains(Entry.PrimitiveSceneInfo);
		const auto Bounds = Proxy->GetBounds();
		for (auto& Face : Faces)
			if ((!bCharacter || !Face.bDirectional) && (Proxy->GetLightingChannelMask() & Face.Light->GetLightingChannelMask()) &&
				Face.Frustum.IntersectBox(Bounds.Origin, Bounds.BoxExtent)) Face.Casters.Add(Entry.PrimitiveSceneInfo);
	});
	// Character faces are added after the octree pass; their casters are the character's members only.
	for (int32 Slot = 0; Slot < CharacterTiles.Num(); ++Slot)
	{
		const auto& Tile = CharacterTiles[Slot];
		const int32 Resolution = Settings.CharacterResolution;
		FFace& Face = Faces.AddDefaulted_GetRef();
		Face.Index = lilToon::ShadowMap::CharacterFaceBegin + Slot; Face.Light = Main; Face.Settings = MainSettings;
		Face.bDirectional = true; Face.bLocalAtlas = bEngineMain; Face.CharacterSlot = Slot;
		Face.CharacterWeight = Tile.Weight; Face.CharacterNormalBias = Tile.NormalBias; Face.CharacterDepthBias = Tile.DepthBias;
		Face.Direction = -FVector(Lights.MainLightDirection);
		const double UsableTexels = double(Resolution - 2 * CharacterShadowGuardTexels);
		const double WorldTexelSizeX = 2.0 * Tile.LightHalfExtent.X / UsableTexels;
		const double WorldTexelSizeY = 2.0 * Tile.LightHalfExtent.Y / UsableTexels;
		Face.WorldTexelSize = float(FMath::Max(WorldTexelSizeX, WorldTexelSizeY));
		const FMatrix Rotation = LightRotation(Face.Direction);
		FVector LightCenter = Tile.LightCenter;
		LightCenter.X = FMath::RoundToDouble(LightCenter.X / WorldTexelSizeX) * WorldTexelSizeX;
		LightCenter.Y = FMath::RoundToDouble(LightCenter.Y / WorldTexelSizeY) * WorldTexelSizeY;
		const FVector Center = Rotation.GetTransposed().TransformVector(LightCenter);
		// Caster shaders do not clamp depth: leave room for _lilShadowCasterBias and the normal inset.
		const double Pad = FMath::Max(0.25 * Tile.LightHalfExtent.Z, 10.0);
		Face.Origin = Center - Face.Direction * (Tile.LightHalfExtent.Z + Pad);
		Face.DepthRange = 2.0 * (Tile.LightHalfExtent.Z + Pad);
		const double WidthX = Tile.LightHalfExtent.X + CharacterShadowGuardTexels * WorldTexelSizeX;
		const double WidthY = Tile.LightHalfExtent.Y + CharacterShadowGuardTexels * WorldTexelSizeY;
		Face.Extent = bEngineMain ? LocalExtent : DirectionalExtent;
		const FIntPoint TileOrigin = Layout.CharacterOrigin(Slot, Resolution);
		Face.Rect = FIntRect(TileOrigin, TileOrigin + FIntPoint(Resolution));
		CreateFaceView(GraphBuilder, *Primary, Head, Face, FReversedZOrthoMatrix(WidthX, WidthY, 1.0 / Face.DepthRange, 0));
		for (const auto* Member : Tile.Members)
		{
			const auto Bounds = Member->Proxy->GetBounds();
			if (Face.Frustum.IntersectBox(Bounds.Origin, Bounds.BoxExtent)) Face.Casters.Add(Member);
		}
		P.CharacterSpheres[Slot] = FVector4f(FVector3f(Tile.Center - Head), float(Tile.Radius));
		// The engine's shadow is taken from where the light leaves the character's sphere, so
		// whatever else stands inside it has to cast into the tile instead.
		if (bEngineMain && Settings.EngineCharacterSkip > 0)
			Scene->PrimitiveOctree.FindElementsWithBoundsTest(FBoxCenterAndExtent(Tile.Center, FVector(Tile.Radius)),
				[&](const FPrimitiveSceneInfoCompact& Entry)
			{
				const auto* Proxy = Entry.Proxy;
				if (!IslilToonShadowMapCaster(Proxy, *Primary, Global.bCastSceneShadows, false) ||
					!(Proxy->GetLightingChannelMask() & Main->GetLightingChannelMask()) || Tile.Members.Contains(Entry.PrimitiveSceneInfo)) return;
				const auto Bounds = Proxy->GetBounds();
				if (Face.Frustum.IntersectBox(Bounds.Origin, Bounds.BoxExtent)) Face.Casters.Add(Entry.PrimitiveSceneInfo);
			});
	}

	P.CharacterControls = FVector4f(CharacterMode == 2 ? 0.0f : float(CharacterTiles.Num()),
		Layout.RegionY, Layout.Region.X, Layout.Region.Y);
	SET_DWORD_STAT(STAT_lilShadowCharacters, CharacterTiles.Num());
	SET_DWORD_STAT(STAT_lilShadowCharacterCandidates, CharacterCandidates);
	SET_DWORD_STAT(STAT_lilShadowCharacterExcluded, CascadeExcluded.Num());
	const auto CreateAtlas = [&GraphBuilder](FIntPoint Extent, const TCHAR* Name)
	{
		return GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_ShadowDepth, FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable | TexCreate_ShaderResource), Name);
	};
	if (!bEngineCascades && P.Controls.X > 0) Maps->DirectionalAtlas = CreateAtlas(DirectionalExtent, TEXT("lilToon.ShadowMap.CSM"));
	if (UsedLights || (bEngineMain && CharacterTiles.Num())) Maps->LocalAtlas = CreateAtlas(LocalExtent, TEXT("lilToon.ShadowMap.Local"));
	const int32 DepthBytes = (Maps->DirectionalAtlas && !bEngineCascades ? DirectionalExtent.X * DirectionalExtent.Y * 2 : 0) +
		(Maps->LocalAtlas ? LocalExtent.X * LocalExtent.Y * 2 : 0);
	SET_DWORD_STAT(STAT_lilShadowBytes, DepthBytes);
	SET_DWORD_STAT(STAT_lilShadowFaces, Faces.Num());
	SET_DWORD_STAT(STAT_lilShadowDraws, 0);
	auto* Collector = GraphBuilder.AllocObject<FShadowCollector>(GraphBuilder, *Primary, Faces);
	if (CVarShadowMapLog.GetValueOnRenderThread())
	{
		int32 Batches = 0;
		for (int32 I=0; I<Faces.Num(); ++I) Batches += Collector->Draws[I].Num();
		UE_LOG(LoglilToonShadowMap, Display, TEXT("CSM=%d LocalLights=%d LocalFaces=%d Point=%d Eyes=%d Batches=%d DepthBytes=%d Chars=%d/%d CharRes=%d CharExcluded=%d Atlas=%dx%d"),
			int32(P.Controls.X), UsedLights, UsedLocalFaces, HasPoint ? 1 : 0, Eyes.Num(), Batches, DepthBytes,
			CharacterTiles.Num(), CharacterCandidates, CharacterTiles.IsEmpty() ? 0 : Settings.CharacterResolution, CascadeExcluded.Num(),
			DirectionalExtent.X, DirectionalExtent.Y);
		if (CVarShadowMapLog.GetValueOnRenderThread() >= 2)
			for (int32 Slot = 0; Slot < CharacterTiles.Num(); ++Slot)
			{
				const auto& Tile = CharacterTiles[Slot];
				const double Usable = double(Settings.CharacterResolution - 2 * CharacterShadowGuardTexels);
				UE_LOG(LoglilToonShadowMap, Display, TEXT("Char Slot=%d Key=%u R=%.3f HalfXY=(%.2f,%.2f) Step=%d Texel=(%.4f,%.4f) W=%.3f Score=%.4f Members=%d Casters=%d"),
					Slot, Tile.Key, Tile.Radius, Tile.LightHalfExtent.X, Tile.LightHalfExtent.Y, Tile.RadiusStep,
					2.0 * Tile.LightHalfExtent.X / Usable, 2.0 * Tile.LightHalfExtent.Y / Usable,
					Tile.Weight, Tile.Score, Tile.Members.Num(), Faces[Faces.Num() - CharacterTiles.Num() + Slot].Casters.Num());
			}
	}
	bool ClearedDirectional = false, ClearedLocal = false;
	for (int32 I = 0; I < Faces.Num(); ++I)
	{
		const auto& Face = Faces[I];
		const int32 Index = Face.Index;
		P.Matrices[Index] = FMatrix44f(FTranslationMatrix(Head) * Face.WorldToClip);
		P.Tiles[Index] = FVector4f(float(Face.Rect.Width()) / Face.Extent.X, float(Face.Rect.Height()) / Face.Extent.Y,
			float(Face.Rect.Min.X) / Face.Extent.X, float(Face.Rect.Min.Y) / Face.Extent.Y);
		const bool bCharacter = Face.CharacterSlot != INDEX_NONE;
		const float Bias = Face.Settings.DepthBias < 0 ? Settings.DepthBias : Face.Settings.DepthBias;
		const bool Soft = Face.Settings.Mode == ElilToonLightShadowMode::Inherit ? Settings.Filter == ElilToonShadowMapFilter::Soft :
			Face.Settings.Mode == ElilToonLightShadowMode::Soft;
		// A character tile spans only the character's depth; its bias is authored in centimetres.
		P.FaceControls[Index] = bCharacter ?
			FVector4f(float(Face.CharacterDepthBias / Face.DepthRange), Soft ? 1.0f : 0.0f, Face.CharacterWeight, Face.Light->GetLightingChannelMask()) :
			FVector4f(Bias / 65535.0f, Soft ? 1.0f : 0.0f, Face.Settings.Strength, Face.Light->GetLightingChannelMask());
		const bool bOwnDirectionalAtlas = Face.bDirectional && !Face.bLocalAtlas;
		check(!bEngineCascades || !bOwnDirectionalAtlas); // the engine's atlas is never a render target here
		FRDGTextureRef Atlas = bOwnDirectionalAtlas ? Maps->DirectionalAtlas : Maps->LocalAtlas;
		bool& Cleared = bOwnDirectionalAtlas ? ClearedDirectional : ClearedLocal;
		FlilToonViewResources ShadowResources;
		ShadowResources.lilViewRect = Face.Rect; ShadowResources.lilTextureExtent = Face.Extent;
		ShadowResources.lilDepthMSAA = FRDGTextureMSAA(Atlas); ShadowResources.lilDepth = Atlas;
		auto* Params = GraphBuilder.AllocParameters<FlilToonMeshPassParameters>();
		lilToon::Renderer::Private::SetuplilToonMeshPassParameters(GraphBuilder, *Face.View, ShadowResources, *Params, {}, false, false);
		Params->View.View = Face.View->ViewUniformBuffer;
		Params->RenderTargets.DepthStencil = FDepthStencilBinding(Atlas, Cleared ? ERenderTargetLoadAction::ELoad : ERenderTargetLoadAction::EClear,
			ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);
		Cleared = true;
		FlilToonViewLightParameters CasterLights;
		CasterLights.bHasMainLight = true; CasterLights.MainLightDirection = FVector3f(-Face.Direction);
		CasterLights.bReferenceShadowCaster = true; CasterLights.bReferenceShadowDither = Face.bDirectional || Face.bPoint;
		CasterLights.bShadowMapCaster = true;
		const bool bHighQualityBias = bCharacter || !Face.bDirectional;
		CasterLights.ShadowMapRasterSlopeBias = bHighQualityBias ? CharacterShadowRasterSlopeBias : 1.0f;
		CasterLights.ShadowMapRasterConstantBias = bHighQualityBias ? CharacterShadowRasterConstantBias : 1.0f;
		CasterLights.ShadowMapCasterControls = FVector4f(1, Face.bDirectional ? 0 : Face.bPoint ? 2 : 1, Face.WorldTexelSize,
			bCharacter ? Face.CharacterNormalBias : Face.Settings.NormalBias < 0 ? Settings.NormalBias : Face.Settings.NormalBias);
		CasterLights.ShadowMapLightPosition = FVector4f(FVector3f(Face.Origin + Face.View->ViewMatrices.GetPreViewTranslation()), 0);
		CasterLights.MainLightChannelMask = Face.Light->GetLightingChannelMask();
		CasterLights.ShadowMapUniformBuffer = Params->ShadowMap.GetUniformBufferRef();
		FMeshPassProcessorRenderState State;
		State.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
		State.SetDepthStencilState(TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI());
		INC_DWORD_STAT_BY(STAT_lilShadowDraws, Collector->Draws[I].Num());
		// The legacy dynamic-pass path draws MeshDrawCommand::NumInstances from the first scene instance,
		// which is 1 for ISM batches that fetch their count from the scene and the run count for HISM /
		// foliage. Expand instances through GPU Scene instead; no manager means no GPU instance culling.
		auto* Pass = GraphBuilder.AllocObject<FSimpleMeshDrawCommandPass>(*Face.View, nullptr);
		{
			FMeshPassDrawListContext* DrawContext = Pass->GetDynamicPassMeshDrawListContext();
			FlilToonDepthMeshProcessor ToonProcessor(Scene, Face.View->GetFeatureLevel(), Face.View, State, CasterLights, true, false, DrawContext);
			for (const auto& Draw : Collector->Draws[I])
			{
				FlilToonResolvedMeshBatch Resolved;
				if (ResolvelilToonMeshBatch(*Draw.Mesh, Draw.Proxy, Resolved)) ToonProcessor.AddMeshBatch(*Draw.Mesh, ~0ull, Draw.Proxy, Draw.StaticId);
				else AddlilToonStandardShadowMesh(DrawContext, Scene, *Face.View, *Draw.Mesh, Draw.Proxy, Draw.StaticId,
					CasterLights.ShadowMapRasterSlopeBias, CasterLights.ShadowMapRasterConstantBias);
			}
		}
		const auto SceneUniforms = Params->InstanceCullingDrawParams.Scene;
		const auto DummyInstanceCulling = Params->InstanceCullingDrawParams.InstanceCulling;
		Pass->BuildRenderingCommands(GraphBuilder, *Face.View, *Scene, Params->InstanceCullingDrawParams);
		// Without a manager the build leaves these empty; the mesh shaders still read GPU Scene through them.
		if (!Params->InstanceCullingDrawParams.Scene) Params->InstanceCullingDrawParams.Scene = SceneUniforms;
		if (!Params->InstanceCullingDrawParams.InstanceCulling) Params->InstanceCullingDrawParams.InstanceCulling = DummyInstanceCulling;
		GraphBuilder.AddPass(RDG_EVENT_NAME("lilToon.ShadowMap.%s%d",
			bCharacter ? TEXT("Character") : Face.bDirectional ? TEXT("Cascade") : TEXT("Local"), bCharacter ? Face.CharacterSlot : Index),
			Params, ERDGPassFlags::Raster, [Pass, Params, Rect = Face.Rect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(Rect.Min.X, Rect.Min.Y, 0.0f, Rect.Max.X, Rect.Max.Y, 1.0f);
			RHICmdList.SetScissorRect(true, Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
			Pass->SubmitDraw(RHICmdList, Params->InstanceCullingDrawParams);
			// Later lilToon passes in the same command list must not inherit the atlas tile.
			RHICmdList.SetScissorRect(false, 0, 0, 0, 0);
		});
	}
}
