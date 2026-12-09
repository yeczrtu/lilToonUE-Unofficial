#include "lilToonCompiledMaterialRenderer.h"

#include "Misc/ScopeLock.h"
#include "RenderingThread.h"

namespace
{
uint8 GlilToonRendererPayloadAbiAnchor = 0;
}

FlilToonRendererCompiledMaterial::FlilToonRendererCompiledMaterial(
	FlilToonMaterialRenderParameters&& InRenderParameters)
	: RenderParameters(MoveTemp(InRenderParameters))
{
}

FRHIUniformBuffer* FlilToonRendererCompiledMaterial::GetMaterialUniformBuffer() const
{
	if (FRHIUniformBuffer* Cached = MaterialUniformBufferFastPath.load(std::memory_order_acquire))
	{
		return Cached;
	}

	// The graph-lifetime mesh gather resolves each material on the render
	// thread before parallel draw-command setup can consume it.
	check(IsInParallelRenderingThread());
	FScopeLock Lock(&MaterialUniformBufferCreationLock);
	if (FRHIUniformBuffer* Cached = MaterialUniformBufferFastPath.load(std::memory_order_relaxed))
	{
		return Cached;
	}

	MaterialUniformBuffer =
		TUniformBufferRef<FlilToonMaterialShaderParameters>::CreateUniformBufferImmediate(
			RenderParameters.Shader,
			UniformBuffer_MultiFrame);
	FRHIUniformBuffer* Created = MaterialUniformBuffer.GetReference();
	check(Created);
	MaterialUniformBufferFastPath.store(Created, std::memory_order_release);
	return Created;
}

FName FlilToonRendererCompiledMaterial::PayloadTypeName()
{
	static const FName Name(TEXT("lilToon.Renderer.CompiledMaterial.v4"));
	return Name;
}

uint64 FlilToonRendererCompiledMaterial::PayloadAbiFingerprint()
{
	// This snapshot is process-local, so include a renderer-code identity cookie
	// as well as storage layout. A Live Coding patch gets a new internal anchor
	// even when a reordered payload happens to keep the same size/alignment.
	return 0x4C544F4F4E5F5634ull ^
		(static_cast<uint64>(sizeof(FlilToonRendererCompiledMaterial)) << 32) ^
		(static_cast<uint64>(sizeof(FlilToonMaterialRenderParameters)) << 8) ^
		static_cast<uint64>(alignof(FlilToonRendererCompiledMaterial)) ^
		static_cast<uint64>(reinterpret_cast<UPTRINT>(&GlilToonRendererPayloadAbiAnchor));
}

void FlilToonRendererCompiledMaterial::DestroyPayload(const void* Payload)
{
	delete static_cast<const FlilToonRendererCompiledMaterial*>(Payload);
}

FlilToonCompiledMaterialPayload
FlilToonRendererMaterialCompiler::Compile(
	const FlilToonMaterialDefinition& Definition,
	const FlilToonCompiledMaterialDescriptor& Descriptor) const
{
	check(IsInGameThread());
	FlilToonMaterialRenderParameters RenderParameters =
		FlilToonMaterialRenderParameters::FromMaterialDefinition(Definition);
	RenderParameters.Shader.MaterialFeatureMask =
		static_cast<uint32>(Descriptor.FeatureMask);
	FlilToonCompiledMaterialPayload Payload;
	Payload.Type = FlilToonRendererCompiledMaterial::PayloadTypeName();
	Payload.AbiFingerprint = FlilToonRendererCompiledMaterial::PayloadAbiFingerprint();
	Payload.Data = new FlilToonRendererCompiledMaterial(
		MoveTemp(RenderParameters));
	Payload.Destroy = &FlilToonRendererCompiledMaterial::DestroyPayload;
	return Payload;
}

const FlilToonRendererCompiledMaterial* GetlilToonRendererCompiledMaterial(
	const TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>& Snapshot)
{
	if (!Snapshot ||
		Snapshot->GetCompilerGeneration() != lilToon::CompiledMaterial::GetCompilerGeneration() ||
		Snapshot->GetPayloadType() != FlilToonRendererCompiledMaterial::PayloadTypeName() ||
		Snapshot->GetPayloadAbiFingerprint() != FlilToonRendererCompiledMaterial::PayloadAbiFingerprint())
	{
		return nullptr;
	}
	return static_cast<const FlilToonRendererCompiledMaterial*>(Snapshot->GetPayloadData());
}
