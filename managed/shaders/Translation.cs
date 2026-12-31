using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Ryujinx.Common.Memory;
using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.Translation;

namespace SwitchPort.Shaders;

[Flags]
internal enum HostFeatures : uint
{
    FragmentInterlock = 1 << 0,
    BarrierDivergence = 1 << 1,
    Float64 = 1 << 2,
    ScaledVertexFormats = 1 << 3,
    SnormBufferTextures = 1 << 4,
    LayerFromVertex = 1 << 5,
    TextureShadowLod = 1 << 6,
    ViewportMask = 1 << 7,
    GeometryPassthrough = 1 << 8,
    PreservesNan = 1 << 9,
}

[Flags]
internal enum StateFlags : uint
{
    EarlyDepthTest = 1 << 0,
    OriginUpperLeft = 1 << 1,
    PointSizeFromShader = 1 << 2,
    DualSourceBlend = 1 << 3,
    TessellationClockwise = 1 << 4,
}

/// <summary>One shader and everything outside its code that its translation depends on.</summary>
[StructLayout(LayoutKind.Sequential)]
internal unsafe struct TranslationRequest
{
    public byte* Code;
    public byte* Constants;
    public int CodeBytes;
    public int ConstantBytes;
    public int DescriptorSet;
    public int IsCompute;
    public fixed int WorkgroupSize[3];
    public int SharedMemoryBytes;
    public int LocalMemoryBytes;
    public HostFeatures Host;
    public StateFlags State;
    public int SubgroupSize;
    public int StorageOffsetAlignment;
    public int GatherBiasBits;

    /// <summary>Outputs the next stage reads and this one never writes: a bit per component, four per attribute.</summary>
    public fixed uint UnwrittenOutputs[4];
    public InputTopology Topology;
    public TessPatchType TessellationPatch;
    public TessSpacing TessellationSpacing;
    public float PointSize;
    public fixed byte AttributeTypes[32];
    public fixed byte FragmentOutputTypes[8];

    /// <summary>Sampler types by texture slot, 0 when nothing is bound: 128 combined, then 128 separate.</summary>
    public fixed ushort TextureTypes[Handles.TextureSlots];
    public fixed ushort ImageTypes[Handles.ImageSlots];
    public fixed byte ImageFormats[Handles.ImageSlots];
}

/// <summary>Where NVN's driver keeps texture handles: constant buffer 2, one 32-bit handle every 8 bytes.</summary>
internal static class Handles
{
    public const int ConstantBuffer = 2;
    public const int TextureSlots = 256;
    public const int ImageSlots = 8;

    private const int CombinedBase = 0x20;
    private const int ImageBase = 0x120;
    private const int SeparateTextureBase = 0x168;
    private const int SeparateSamplerBase = 0x568;
    private const int SeparateSlot0 = 128;

    /// <summary>Handle words up to the end of the separate sampler table.</summary>
    public const int Words = (SeparateSamplerBase + 8 * 128) / 8;

    /// <summary>The texture or image slot a translator handle names, or -1.</summary>
    public static int Slot(int handle, int constantBuffer, bool image)
    {
        if (constantBuffer >= 0 && (constantBuffer & 0xFFFF) != ConstantBuffer)
        {
            return -1;
        }

        (int first, int second, TextureHandleType type) = TextureHandle.UnpackOffsets(handle);
        int slot = SlotOfOffset(first * 4, image);
        bool single = type is TextureHandleType.CombinedSampler or TextureHandleType.SeparateConstantSamplerHandle;
        return slot >= 0 || single ? slot : SlotOfOffset(second * 4, image);
    }

    private static int SlotOfOffset(int offset, bool image)
    {
        if (offset % 8 != 0)
        {
            return -1;
        }

        if (image)
        {
            return offset is >= ImageBase and < ImageBase + 8 * ImageSlots ? (offset - ImageBase) / 8 : -1;
        }

        return offset switch
        {
            >= CombinedBase and < SeparateTextureBase => (offset - CombinedBase) / 8,
            >= SeparateTextureBase and < SeparateSamplerBase => SeparateSlot0 + (offset - SeparateTextureBase) / 8,
            _ => -1,
        };
    }
}

internal enum BindingRange
{
    ConstantBuffers,
    StorageBuffers,
    Images,
    ImageBuffers,
    TextureBuffers,
    Textures,
}

/// <summary>
/// Every stage has the same descriptor set layout, so shaders of any origin draw together. The renderer's
/// nvn/descriptor_layout.h holds the same numbers. Binding 0 stays free: the translator names its support buffer 0.
/// </summary>
internal static class BindingRanges
{
    public static (int First, int Count) Of(BindingRange range) => range switch
    {
        BindingRange.ConstantBuffers => (1, 18),
        BindingRange.StorageBuffers => (19, 16),
        BindingRange.Images => (35, 16),
        BindingRange.ImageBuffers => (51, 8),
        BindingRange.TextureBuffers => (59, 16),
        BindingRange.Textures => (75, 64),
        _ => throw new ArgumentOutOfRangeException(nameof(range)),
    };
}

/// <summary>Answers the translator's questions from a request, and hands out binding numbers.</summary>
internal sealed unsafe class RequestAccessor(TranslationRequest* request) : IGpuAccessor
{
    // The renderer's kSamplerSigned and kSamplerUnsigned: a bound texture whose format holds integers.
    private const ushort SignedTexture = 1 << 11;
    private const ushort UnsignedTexture = 1 << 12;

    private readonly int[] _taken = new int[Enum.GetValues<BindingRange>().Length];

    public List<string> Messages { get; } = [];

    public void Log(string message) => Messages.Add(message);

    private SetBindingPair Take(BindingRange range)
    {
        (int first, int count) = BindingRanges.Of(range);
        int index = _taken[(int)range]++;

        if (index >= count)
        {
            throw new NotSupportedException($"the shader uses more than {count} resources of kind {range}");
        }

        return new SetBindingPair(request->DescriptorSet, first + index);
    }

    public SetBindingPair CreateConstantBufferBinding(int index) => Take(BindingRange.ConstantBuffers);
    public SetBindingPair CreateStorageBufferBinding(int index) => Take(BindingRange.StorageBuffers);
    public SetBindingPair CreateImageBinding(int count, bool isBuffer) => Take(isBuffer ? BindingRange.ImageBuffers : BindingRange.Images);
    public SetBindingPair CreateTextureBinding(int count, bool isBuffer) => Take(isBuffer ? BindingRange.TextureBuffers : BindingRange.Textures);

    public ReadOnlySpan<ulong> GetCode(ulong address, int minimumSize) => address >= (ulong)request->CodeBytes
        ? default
        : MemoryMarshal.Cast<byte, ulong>(new ReadOnlySpan<byte>(request->Code + address, request->CodeBytes - (int)address));

    public uint ConstantBuffer1Read(int offset)
    {
        if (offset < 0 || offset + sizeof(uint) > request->ConstantBytes)
        {
            Log($"reads its own constants at {offset:X}, past their {request->ConstantBytes:X} bytes");
            return 0;
        }

        return *(uint*)(request->Constants + offset);
    }

    public int QueryComputeLocalSizeX() => request->WorkgroupSize[0];
    public int QueryComputeLocalSizeY() => request->WorkgroupSize[1];
    public int QueryComputeLocalSizeZ() => request->WorkgroupSize[2];
    public int QueryComputeSharedMemorySize() => request->SharedMemoryBytes;
    public int QueryComputeLocalMemorySize() => request->LocalMemoryBytes;

    public GpuGraphicsState QueryGraphicsState()
    {
        Array32<AttributeType> attributes = default;
        Array8<AttributeType> outputs = default;

        for (int index = 0; index < 32; index++)
        {
            attributes[index] = (AttributeType)request->AttributeTypes[index];
        }

        for (int index = 0; index < 8; index++)
        {
            outputs[index] = (AttributeType)request->FragmentOutputTypes[index];
        }

        return new GpuGraphicsState(
            earlyZForce: Has(StateFlags.EarlyDepthTest),
            topology: request->Topology,
            tessCw: Has(StateFlags.TessellationClockwise),
            tessPatchType: request->TessellationPatch,
            tessSpacing: request->TessellationSpacing,
            alphaToCoverageEnable: false,
            alphaToCoverageDitherEnable: false,
            viewportTransformDisable: false,
            depthMode: false,
            programPointSizeEnable: Has(StateFlags.PointSizeFromShader),
            pointSize: request->PointSize,
            alphaTestCompare: AlphaTestOp.Always,
            alphaTestReference: 0,
            attributeTypes: attributes,
            hasConstantBufferDrawParameters: true,
            fragmentOutputTypes: outputs,
            dualSourceBlendEnable: Has(StateFlags.DualSourceBlend),
            yNegateEnabled: false,
            originUpperLeft: Has(StateFlags.OriginUpperLeft),
            halvePrimitiveId: false);
    }

    public bool QueryHostReducedPrecision() => false;
    public int QueryHostGatherBiasPrecision() => request->GatherBiasBits;
    public int QueryHostStorageBufferOffsetAlignment() => request->StorageOffsetAlignment;
    // A buffer is bound at the card's alignment below its address. Guest addresses are multiples of 4 at least.
    public bool QueryHasUnalignedStorageBuffer() => request->StorageOffsetAlignment > 4;
    public int QueryHostSubgroupSize() => request->SubgroupSize;
    public bool QueryHostSupportsFragmentShaderInterlock() => Has(HostFeatures.FragmentInterlock);
    public bool QueryHostSupportsShaderBarrierDivergence() => Has(HostFeatures.BarrierDivergence);
    public bool QueryHostPreservesNan() => Has(HostFeatures.PreservesNan);
    public bool QueryHostSupportsShaderFloat64() => Has(HostFeatures.Float64);
    public bool QueryHostSupportsScaledVertexFormats() => Has(HostFeatures.ScaledVertexFormats);
    public bool QueryHostSupportsSnormBufferTextureFormat() => Has(HostFeatures.SnormBufferTextures);
    public bool QueryHostSupportsLayerVertexTessellation() => Has(HostFeatures.LayerFromVertex);
    public bool QueryHostSupportsViewportIndexVertexTessellation() => Has(HostFeatures.LayerFromVertex);
    public bool QueryHostSupportsTextureShadowLod() => Has(HostFeatures.TextureShadowLod);
    public bool QueryHostSupportsViewportMask() => Has(HostFeatures.ViewportMask);
    public bool QueryHostSupportsGeometryShaderPassthrough() => Has(HostFeatures.GeometryPassthrough);
    public bool QueryHostSupportsNonConstantTextureOffset() => false;

    public int QuerySamplerArrayLengthFromPool() => 1 << 12;
    public int QueryTextureArrayLengthFromPool() => 1 << 20;
    public int QueryTextureArrayLengthFromBuffer(int slot) => slot == Handles.ConstantBuffer ? Handles.Words : 32;

    private readonly HashSet<int> _askedSlots = [];

    /// <summary>Whether the code depends on the kind of texture in the slot a handle names.</summary>
    public bool AskedForKind(int handle, int cbufSlot) => _askedSlots.Contains(Handles.Slot(handle, cbufSlot, image: false));

    public SamplerType QuerySamplerType(int handle, int cbufSlot = -1)
    {
        int slot = Handles.Slot(handle, cbufSlot, image: false);
        _askedSlots.Add(slot);
        int image = Handles.Slot(handle, cbufSlot, image: true);
        ushort type = image >= 0 ? request->ImageTypes[image] : slot >= 0 ? request->TextureTypes[slot] : (ushort)0;

        if (type == 0)
        {
            Log($"asks for the type of handle {handle:X} in constant buffer {cbufSlot}, where nothing known is bound");
            return SamplerType.Texture2D;
        }

        return (SamplerType)(type & ~(SignedTexture | UnsignedTexture));
    }

    public AttributeType QuerySampledType(int handle, int cbufSlot = -1)
    {
        int slot = Handles.Slot(handle, cbufSlot, image: false);
        ushort type = slot >= 0 ? request->TextureTypes[slot] : (ushort)0;
        return (type & UnsignedTexture) != 0 ? AttributeType.Uint : (type & SignedTexture) != 0 ? AttributeType.Sint : AttributeType.Float;
    }

    public TextureFormat QueryTextureFormat(int handle, int cbufSlot = -1)
    {
        int slot = Handles.Slot(handle, cbufSlot, image: true);

        if (slot < 0 || request->ImageFormats[slot] == 0)
        {
            Log($"asks for the format of image handle {handle:X} in constant buffer {cbufSlot}, where nothing known is bound");
            return TextureFormat.R8G8B8A8Unorm;
        }

        return (TextureFormat)request->ImageFormats[slot];
    }

    private bool Has(HostFeatures feature) => (request->Host & feature) != 0;
    private bool Has(StateFlags flag) => (request->State & flag) != 0;
}
