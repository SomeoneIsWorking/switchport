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
    private readonly List<Nca> _contents = [];

    public Nca? Program { get; private set; }
    public Nca? Patch { get; private set; }
    public Nca? Control { get; private set; }
    public SortedDictionary<int, Nca> AddOns { get; } = [];
    public ulong ProgramId => Program!.Header.TitleId;

    public GamePackages(string keyFolder, IEnumerable<string> files)
    {
        string titleKeys = Path.Combine(keyFolder, "title.keys");
        _keys = ExternalKeyReader.ReadKeyFile(Path.Combine(keyFolder, "prod.keys"), File.Exists(titleKeys) ? titleKeys : null);

        foreach (string file in files)
        {
            Add(file);
        }

        Classify();
    }

    private void Add(string file)
    {
        LocalStorage storage = new(file, FileAccess.Read);

        if (Path.GetExtension(file).Equals(".xci", StringComparison.OrdinalIgnoreCase))
        {
            AddPartition(new Xci(_keys, storage).OpenPartition(XciPartitionType.Secure));
            return;
        }

        PartitionFileSystem partition = new();
        partition.Initialize(storage).ThrowIfFailure();
        AddPartition(partition);
    }

    private void AddPartition(IFileSystem partition)
    {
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
            _contents.Add(new Nca(_keys, new FileStorage(file.Release())));
        }
    }

    private void Classify()
    {
        foreach (Nca nca in _contents)
        {
            switch (nca.Header.ContentType)
            {
                case NcaContentType.Program when nca.IsPatch:
                    Patch = nca;
                    break;
                case NcaContentType.Program:
                    Program = nca;
                    break;
                // The update's control data replaces the base's.
                case NcaContentType.Control when Control == null || nca.Header.SdkVersion.Version > Control.Header.SdkVersion.Version:
                    Control = nca;
                    break;
                case NcaContentType.PublicData:
                    AddOns[(int)(nca.Header.TitleId & 0xFFF)] = nca;
                    break;
            }
        }

        if (Program == null)
        {
            throw new InvalidDataException("none of the packages holds the base game's program");
        }
    }

    public IFileSystem OpenExecutables() => Patch == null
        ? Program!.OpenFileSystem(NcaSectionType.Code, IntegrityCheckLevel.None)
        : Program!.OpenFileSystemWithPatch(Patch, NcaSectionType.Code, IntegrityCheckLevel.None);

    public IStorage OpenRomFs() => Patch == null
        ? Program!.OpenStorage(NcaSectionType.Data, IntegrityCheckLevel.None)
        : Program!.OpenStorageWithPatch(Patch, NcaSectionType.Data, IntegrityCheckLevel.None);
}
