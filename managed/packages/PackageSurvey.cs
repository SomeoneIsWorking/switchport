using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using LibHac.Common;
using LibHac.Common.Keys;
using LibHac.Fs;
using LibHac.Fs.Fsa;
using LibHac.FsSystem;
using LibHac.Tools.Es;
using LibHac.Tools.Fs;
using LibHac.Tools.FsSystem;
using LibHac.Tools.FsSystem.NcaUtils;

namespace SwitchPort.Packages;

internal enum PackageForm : int
{
    None = 0,
    Card = 1,
    Package = 2,
}

/// <summary>What a file is and which titles it holds, without opening the game.</summary>
internal sealed class PackageSurvey
{
    private const uint CardMagic = 0x44414548; // HEAD
    private const uint PackageMagic = 0x30534650; // PFS0
    private const int CardMagicPlace = 0x100;

    public PackageForm Form { get; }

    /// <summary>From the tickets, which need no key; with a key file from the contents too.</summary>
    public SortedSet<ulong> Titles { get; } = [];

    public PackageSurvey(string keyFile, string file)
    {
        Form = ReadForm(file);
        if (Form == PackageForm.None)
        {
            return;
        }

        KeySet keys = keyFile.Length == 0 ? new KeySet() : GamePackages.ReadKeys(keyFile);
        using LocalStorage storage = new(file, FileAccess.Read);
        IFileSystem partition = GamePackages.OpenPartition(keys, storage, Form);

        foreach (DirectoryEntryEx entry in partition.EnumerateEntries("/", "*.tik"))
        {
            using UniqueRef<IFile> ticket = new();
            partition.OpenFile(ref ticket.Ref, entry.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            Titles.Add(BinaryPrimitives.ReadUInt64BigEndian(new Ticket(ticket.Get.AsStream()).RightsId));
        }

        if (keyFile.Length == 0)
        {
            return;
        }

        foreach (DirectoryEntryEx entry in partition.EnumerateEntries("/", "*.nca"))
        {
            using UniqueRef<IFile> content = new();
            partition.OpenFile(ref content.Ref, entry.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            Titles.Add(new Nca(keys, new FileStorage(content.Release())).Header.TitleId);
        }
    }

    public static PackageForm ReadForm(string file)
    {
        using FileStream stream = File.OpenRead(file);
        Span<byte> start = stackalloc byte[CardMagicPlace + sizeof(uint)];
        if (stream.ReadAtLeast(start, start.Length, throwOnEndOfStream: false) < start.Length)
        {
            return PackageForm.None;
        }

        if (BinaryPrimitives.ReadUInt32LittleEndian(start) == PackageMagic)
        {
            return PackageForm.Package;
        }

        return BinaryPrimitives.ReadUInt32LittleEndian(start[CardMagicPlace..]) == CardMagic ? PackageForm.Card : PackageForm.None;
    }
}
