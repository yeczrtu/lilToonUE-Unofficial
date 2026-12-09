#pragma once

#include <atomic>

#include "HAL/CriticalSection.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialRenderParameters.h"

class FlilToonRendererCompiledMaterial final
{
public:
	explicit FlilToonRendererCompiledMaterial(FlilToonMaterialRenderParameters&& InRenderParameters);

	const FlilToonMaterialRenderParameters& GetRenderParameters() const
	{
		return RenderParameters;
	}

	/**
	 * Returns the immutable material constant buffer shared by every draw that
	 * references this compiled snapshot. Creation is deferred until the payload
	 * is first consumed by the render thread so compilation remains RHI-free.
	 */
	FRHIUniformBuffer* GetMaterialUniformBuffer() const;

	static FName PayloadTypeName();
	static uint64 PayloadAbiFingerprint();
	static void DestroyPayload(const void* Payload);

private:
	const FlilToonMaterialRenderParameters RenderParameters;
	mutable TUniformBufferRef<FlilToonMaterialShaderParameters> MaterialUniformBuffer;
	mutable std::atomic<FRHIUniformBuffer*> MaterialUniformBufferFastPath{ nullptr };
	mutable FCriticalSection MaterialUniformBufferCreationLock;
};

class FlilToonRendererMaterialCompiler final : public IlilToonMaterialCompiler
{
public:
	virtual FlilToonCompiledMaterialPayload Compile(
		const FlilToonMaterialDefinition& Definition,
		const FlilToonCompiledMaterialDescriptor& Descriptor) const override;
};

const FlilToonRendererCompiledMaterial* GetlilToonRendererCompiledMaterial(
	const TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>& Snapshot);
