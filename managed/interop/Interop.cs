using System;
using System.Runtime.InteropServices;
using System.Text;

namespace SwitchPort;

/// <summary>Shared conventions of the exported C functions: handles, UTF-8 strings and the last error.</summary>
internal static unsafe class Interop
{
    [ThreadStatic] private static byte[]? s_lastError;

    public static string Text(byte* utf8) => Marshal.PtrToStringUTF8((nint)utf8) ?? "";

    public static nint Handle(object value) => GCHandle.ToIntPtr(GCHandle.Alloc(value));

    public static T Target<T>(nint handle) where T : class => (T)GCHandle.FromIntPtr(handle).Target!;

    public static void Free(nint handle) => GCHandle.FromIntPtr(handle).Free();

    public static void Fail(Exception error) => s_lastError = Encoding.UTF8.GetBytes(error.Message);

    /// <summary>Copies the calling thread's last error; returns its length in bytes.</summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_last_error")]
    public static int LastError(byte* buffer, int capacity)
    {
        byte[] text = s_lastError ?? [];
        text.AsSpan(0, Math.Min(text.Length, capacity)).CopyTo(new Span<byte>(buffer, capacity));
        return text.Length;
    }
}
