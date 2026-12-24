using System;
using System.Collections.Generic;
using System.IO;
using Path = System.IO.Path;
using LibHac.Common;
using LibHac.Common.Keys;
using LibHac.Fs;
using LibHac.Fs.Fsa;
using LibHac.FsSystem;
using LibHac.Spl;
using LibHac.Tools.Es;
using LibHac.Tools.Fs;
using LibHac.Tools.FsSystem;
using LibHac.Tools.FsSystem.NcaUtils;

namespace SwitchPort.Packages;

/// <summary>The program, control data and add-on content of one title, read in place from the player's packages.</summary>
internal sealed class GamePackages
{
    private readonly KeySet _keys;
    private readonly List<List<Nca>> _packages = [];

    public Nca? Program { get; private set; }
    public Nca? Patch { get; private set; }
    public Nca? Control { get; private set; }
    public SortedDictionary<int, Nca> AddOns { get; } = [];
    public ulong ProgramId => Program!.Header.TitleId;

    /// <summary>Reads the console's keys, and the title keys when a title.keys is beside them.</summary>
    public static KeySet ReadKeys(string keyFile)
    {
        string titleKeys = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(keyFile))!, "title.keys");
        return ExternalKeyReader.ReadKeyFile(keyFile, File.Exists(titleKeys) ? titleKeys : null);
    }

    public static IFileSystem OpenPartition(KeySet keys, IStorage storage, PackageForm form)
    {
        if (form == PackageForm.Card)
        {
            return new Xci(keys, storage).OpenPartition(XciPartitionType.Secure);
        }

        PartitionFileSystem partition = new();
        partition.Initialize(storage).ThrowIfFailure();
        return partition;
    }

    public GamePackages(string keyFile, IEnumerable<string> files)
    {
        _keys = ReadKeys(keyFile);

        foreach (string file in files)
        {
            Add(file);
        }

        Classify();
    }

    private void Add(string file)
    {
        PackageForm form = PackageSurvey.ReadForm(file);

        if (form == PackageForm.None)
        {
            throw new InvalidDataException($"{Path.GetFileName(file)} is neither an XCI nor an NSP");
        }

        AddPartition(OpenPartition(_keys, new LocalStorage(file, FileAccess.Read), form));
    }

    private void AddPartition(IFileSystem partition)
    {
        List<Nca> contents = [];
        _packages.Add(contents);

        foreach (DirectoryEntryEx entry in partition.EnumerateEntries("/", "*.tik"))
        {
            using UniqueRef<IFile> file = new();
            partition.OpenFile(ref file.Ref, entry.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            Ticket ticket = new(file.Get.AsStream());

            _keys.ExternalKeySet.Remove(new RightsId(ticket.RightsId));
            _keys.ExternalKeySet.Add(new RightsId(ticket.RightsId), new AccessKey(ticket.GetTitleKey(_keys))).ThrowIfFailure();
        }

        foreach (DirectoryEntryEx entry in partition.EnumerateEntries("/", "*.nca"))
        {
            UniqueRef<IFile> file = new();
            partition.OpenFile(ref file, entry.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
            contents.Add(new Nca(_keys, new FileStorage(file.Release())));
        }
    }

    private void Classify()
    {
        foreach (List<Nca> contents in _packages)
        {
            ClassifyPackage(contents);
        }

        if (Program == null)
        {
            throw new InvalidDataException("none of the packages holds the base game's program");
        }
    }

    private void ClassifyPackage(List<Nca> contents)
    {
        // The update's control data replaces the base's.
        bool isUpdate = contents.Exists(nca => nca.Header.ContentType == NcaContentType.Program && nca.IsPatch);

        foreach (Nca nca in contents)
        {
            switch (nca.Header.ContentType)
            {
                case NcaContentType.Program when nca.IsPatch:
                    Patch = nca;
                    break;
                case NcaContentType.Program:
                    Program = nca;
                    break;
                case NcaContentType.Control when Control == null || isUpdate:
                    Control = nca;
                    break;
                case NcaContentType.PublicData:
                    AddOns[(int)(nca.Header.TitleId & 0xFFF)] = nca;
                    break;
            }
        }
    }

    public IFileSystem OpenExecutables() => Patch == null
        ? Program!.OpenFileSystem(NcaSectionType.Code, IntegrityCheckLevel.None)
        : Program!.OpenFileSystemWithPatch(Patch, NcaSectionType.Code, IntegrityCheckLevel.None);

    public IStorage OpenRomFs() => Patch == null
        ? Program!.OpenStorage(NcaSectionType.Data, IntegrityCheckLevel.None)
        : Program!.OpenStorageWithPatch(Patch, NcaSectionType.Data, IntegrityCheckLevel.None);
}
