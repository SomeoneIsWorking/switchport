using System;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using LibHac.Common;
using LibHac.Fs;
using LibHac.Fs.Fsa;
using LibHac.Tools.FsSystem;
using LibHac.Tools.FsSystem.NcaUtils;

namespace SwitchPort.Packages;

internal static unsafe class PackageExports
{
    private sealed class OpenStorage(IStorage storage)
    {
        public IStorage Storage { get; } = storage;
    }

    /// <summary>Copies the calling thread's last error; returns its length in bytes.</summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_last_error")]
    public static int LastError(byte* buffer, int capacity) => Interop.CopyLastError(buffer, capacity);

    /// <summary>Opens the packages named in a newline-separated list. Returns 0 on failure.</summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_packages_open")]
    public static nint Open(byte* keyFile, byte* files)
    {
        try
        {
            return Interop.Handle(new GamePackages(Interop.Text(keyFile), Interop.Text(files).Split('\n', StringSplitOptions.RemoveEmptyEntries)));
        }
        catch (Exception error)
        {
            Interop.Fail(error);
            return 0;
        }
    }

    /// <summary>
    /// Writes a file's form and the titles it holds; returns how many there are, or -1 on failure. The key file may be empty.
    /// </summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_package_survey")]
    public static int Survey(byte* keyFile, byte* file, PackageForm* form, ulong* titles, int capacity)
    {
        try
        {
            PackageSurvey survey = new(Interop.Text(keyFile), Interop.Text(file));
            *form = survey.Form;
            ulong[] found = [.. survey.Titles];
            found.AsSpan(0, Math.Min(found.Length, capacity)).CopyTo(new Span<ulong>(titles, capacity));
            return found.Length;
        }
        catch (Exception error)
        {
            Interop.Fail(error);
            return -1;
        }
    }

    [UnmanagedCallersOnly(EntryPoint = "spm_packages_program_id")]
    public static ulong ProgramId(nint packages) => Interop.Target<GamePackages>(packages).ProgramId;

    /// <summary>Writes the installed add-on indices; returns how many there are.</summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_packages_add_ons")]
    public static int AddOns(nint packages, int* indices, int capacity)
    {
        int[] keys = [.. Interop.Target<GamePackages>(packages).AddOns.Keys];
        keys.AsSpan(0, Math.Min(keys.Length, capacity)).CopyTo(new Span<int>(indices, capacity));
        return keys.Length;
    }

    /// <summary>Opens a RomFS image: the program's for index 0, an add-on's otherwise.</summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_romfs_open")]
    public static nint OpenRomFs(nint packages, int index, long* size)
    {
        try
        {
            GamePackages game = Interop.Target<GamePackages>(packages);
            IStorage storage = index == 0
                ? game.OpenRomFs()
                : game.AddOns[index].OpenStorage(NcaSectionType.Data, IntegrityCheckLevel.None);
            storage.GetSize(out *size).ThrowIfFailure();
            return Interop.Handle(new OpenStorage(storage));
        }
        catch (Exception error)
        {
            Interop.Fail(error);
            return 0;
        }
    }

    /// <summary>Reads a storage. Safe from several threads. Returns a Horizon result code.</summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_storage_read")]
    public static uint Read(nint storage, long offset, byte* buffer, long size)
    {
        try
        {
            IStorage source = Interop.Target<OpenStorage>(storage).Storage;

            while (size > 0)
            {
                int step = (int)Math.Min(size, 1 << 30);
                LibHac.Result result = source.Read(offset, new Span<byte>(buffer, step));

                if (result.IsFailure())
                {
                    return result.Value;
                }

                offset += step;
                buffer += step;
                size -= step;
            }

            return 0;
        }
        catch (Exception error)
        {
            Interop.Fail(error);
            return LibHac.Fs.ResultFs.DataCorrupted.Value.Value;
        }
    }

    /// <summary>
    /// Reads a file of the program's ExeFS ("main", "main.npdm") or of the control data ("control:/control.nacp").
    /// With a null buffer only the size is returned; -1 when the file is absent.
    /// </summary>
    [UnmanagedCallersOnly(EntryPoint = "spm_packages_read_file")]
    public static long ReadFile(nint packages, byte* name, byte* buffer, long capacity)
    {
        try
        {
            GamePackages game = Interop.Target<GamePackages>(packages);
            string path = Interop.Text(name);
            const string ControlPrefix = "control:";
            bool control = path.StartsWith(ControlPrefix, StringComparison.Ordinal);
            IFileSystem files = control
                ? game.Control!.OpenFileSystem(NcaSectionType.Data, IntegrityCheckLevel.None)
                : game.OpenExecutables();
            path = control ? path[ControlPrefix.Length..] : "/" + path;

            if (!files.FileExists(path))
            {
                return -1;
            }

            using UniqueRef<IFile> file = new();
            files.OpenFile(ref file.Ref, path.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            file.Get.GetSize(out long size).ThrowIfFailure();

            if (buffer != null)
            {
                file.Get.Read(out _, 0, new Span<byte>(buffer, checked((int)Math.Min(size, capacity)))).ThrowIfFailure();
            }

            return size;
        }
        catch (Exception error)
        {
            Interop.Fail(error);
            return -2;
        }
    }

    [UnmanagedCallersOnly(EntryPoint = "spm_close")]
    public static void Close(nint handle) => Interop.Free(handle);
}
