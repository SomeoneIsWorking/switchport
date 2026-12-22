using System;
using System.IO;
using LibHac.Common;
using LibHac.Fs;
using LibHac.Tools.Fs;
using LibHac.Tools.FsSystem;
using LibHac.Tools.FsSystem.NcaUtils;
using LibHac.Tools.FsSystem.RomFs;
using SwitchPort.Packages;
using Path = System.IO.Path;

if (args.Length < 3 || args[0] is "--help" or "-h")
{
    Console.WriteLine("""
        packagetool: looks inside the player's packages, for maintainers.

          packagetool list    <key folder> <package>...              content list and RomFS file list
          packagetool exefs   <key folder> <out folder> <package>... writes the merged ExeFS and control data
          packagetool extract <key folder> <out folder> <romfs glob> <package>...
        """);
    return 0;
}

bool list = args[0] == "list";
int first = args[0] switch { "list" => 2, "exefs" => 3, _ => 4 };
GamePackages game = new(args[1], args[first..]);

if (list)
{
    Console.WriteLine($"program {game.ProgramId:X16} patch {game.Patch?.Header.TitleId:X16} add-ons {string.Join(',', game.AddOns.Keys)}");
    using RomFsFileSystem romFs = new(game.OpenRomFs());

    foreach (DirectoryEntryEx entry in romFs.EnumerateEntries("/", "*", SearchOptions.RecurseSubdirectories))
    {
        Console.WriteLine($"{entry.Size,12} {entry.FullPath}");
    }

    return 0;
}

Directory.CreateDirectory(args[2]);

if (args[0] == "exefs")
{
    game.OpenExecutables().Extract(Path.Combine(args[2], "exefs"));
    game.Control!.OpenFileSystem(NcaSectionType.Data, IntegrityCheckLevel.None).Extract(Path.Combine(args[2], "control"));
}
else
{
    using RomFsFileSystem romFs = new(game.OpenRomFs());

    foreach (DirectoryEntryEx entry in romFs.EnumerateEntries("/", args[3], SearchOptions.RecurseSubdirectories))
    {
        using LibHac.Common.UniqueRef<LibHac.Fs.Fsa.IFile> file = new();
        romFs.OpenFile(ref file.Ref, entry.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
        string target = Path.Combine(args[2], entry.Name);
        using FileStream output = File.Create(target);
        file.Get.AsStream().CopyTo(output);
        Console.WriteLine(target);
    }
}

return 0;
