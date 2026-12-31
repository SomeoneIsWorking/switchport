using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.Translation;

namespace SwitchPort.Shaders;

internal enum BindingKind : int
{
    ConstantBuffer = 0,
    StorageBuffer = 1,
    Texture = 2,
    Image = 3,
}

/// <summary>One resource the translated shader reads, and where the guest keeps it.</summary>
[StructLayout(LayoutKind.Sequential)]
internal struct ShaderBinding
{
    public BindingKind Kind;
    public int Binding;

    /// <summary>Constant buffers: the guest slot. Storage buffers: the constant buffer holding the address.</summary>
    public int Slot;

    /// <summary>Storage buffers: the address's byte offset in that constant buffer.</summary>
    public int Offset;
    public int IsWritten;
    public int SamplerType;
    public int Format;
    public int HandleBuffer;
    public int Handle;
    public int ArrayLength;

    /// <summary>The code would be another for another kind of texture.</summary>
    public int DependsOnKind;
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct TranslationResult
{
    public uint* Code;
    public ShaderBinding* Bindings;
    public byte* Messages;
    public int CodeWords;
    public int BindingCount;
    public int FragmentOutputMap;
    public int Stage;
}

internal static unsafe class ShaderExports
{
    /// <summary>Copies the calling thread's last error; returns its length in bytes.</summary>
    [UnmanagedCallersOnly(EntryPoint = "sps_last_error")]
    public static int LastError(byte* buffer, int capacity) => Interop.CopyLastError(buffer, capacity);

    /// <summary>Translates one shader to SPIR-V. Returns null on failure; free the result with sps_free.</summary>
    [UnmanagedCallersOnly(EntryPoint = "sps_translate")]
    public static TranslationResult* Translate(TranslationRequest* request)
    {
        try
        {
            RequestAccessor accessor = new(request);
            TranslationFlags flags = request->IsCompute != 0 ? TranslationFlags.Compute : TranslationFlags.None;
            TranslationOptions options = new(TargetLanguage.Spirv, TargetApi.Vulkan, flags);
            TranslatorContext context = Translator.CreateContext(0, accessor, options);
            uint* unwritten = request->UnwrittenOutputs;
            context.SetDefaultOutputs(new UInt128(
                (ulong)unwritten[3] << 32 | unwritten[2],
                (ulong)unwritten[1] << 32 | unwritten[0]));
            ShaderProgram program = context.Translate();
            return Pack(program, accessor);
        }
        catch (Exception error)
        {
            // The message alone rarely tells which part of the translator gave up.
            Interop.Fail(new InvalidOperationException(error.ToString(), error));
            return null;
        }
    }

    [UnmanagedCallersOnly(EntryPoint = "sps_free")]
    public static void Free(TranslationResult* result) => NativeMemory.Free(result);

    private static TranslationResult* Pack(ShaderProgram program, RequestAccessor accessor)
    {
        List<ShaderBinding> bindings = Collect(program.Info, accessor);
        byte[] text = Encoding.UTF8.GetBytes(string.Join('\n', accessor.Messages) + "\0");
        int bindingBytes = bindings.Count * sizeof(ShaderBinding);
        byte* memory = (byte*)NativeMemory.Alloc((nuint)(sizeof(TranslationResult) + bindingBytes + program.BinaryCode.Length + text.Length));
        TranslationResult* result = (TranslationResult*)memory;
        ShaderBinding* list = (ShaderBinding*)(memory + sizeof(TranslationResult));
        byte* code = (byte*)list + bindingBytes;
        byte* messageText = code + program.BinaryCode.Length;

        for (int index = 0; index < bindings.Count; index++)
        {
            list[index] = bindings[index];
        }

        program.BinaryCode.CopyTo(new Span<byte>(code, program.BinaryCode.Length));
        text.CopyTo(new Span<byte>(messageText, text.Length));
        *result = new TranslationResult
        {
            Code = (uint*)code,
            Bindings = list,
            Messages = messageText,
            CodeWords = program.BinaryCode.Length / sizeof(uint),
            BindingCount = bindings.Count,
            FragmentOutputMap = program.Info.FragmentOutputMap,
            Stage = (int)program.Info.Stage,
        };
        return result;
    }

    private static List<ShaderBinding> Collect(ShaderProgramInfo info, RequestAccessor accessor)
    {
        List<ShaderBinding> bindings = [];

        foreach (BufferDescriptor buffer in info.CBuffers)
        {
            bindings.Add(new ShaderBinding { Kind = BindingKind.ConstantBuffer, Binding = buffer.Binding, Slot = buffer.Slot });
        }

        foreach (BufferDescriptor buffer in info.SBuffers)
        {
            bindings.Add(new ShaderBinding
            {
                Kind = BindingKind.StorageBuffer,
                Binding = buffer.Binding,
                Slot = buffer.SbCbSlot,
                Offset = buffer.SbCbOffset * sizeof(uint),
                IsWritten = (buffer.Flags & BufferUsageFlags.Write) != 0 ? 1 : 0,
            });
        }

        foreach (TextureDescriptor texture in info.Textures)
        {
            bindings.Add(Describe(BindingKind.Texture, texture, accessor));
        }

        foreach (TextureDescriptor image in info.Images)
        {
            bindings.Add(Describe(BindingKind.Image, image, accessor));
        }

        return bindings;
    }

    private static ShaderBinding Describe(BindingKind kind, TextureDescriptor texture, RequestAccessor accessor) => new()
    {
        Kind = kind,
        Binding = texture.Binding,
        SamplerType = (int)texture.Type,
        Format = (int)texture.Format,
        HandleBuffer = texture.CbufSlot,
        Handle = texture.HandleIndex,
        ArrayLength = texture.ArrayLength,
        DependsOnKind = accessor.AskedForKind(texture.HandleIndex, texture.CbufSlot) ? 1 : 0,
        IsWritten = (texture.Flags & TextureUsageFlags.ImageStore) != 0 ? 1 : 0,
    };
}
