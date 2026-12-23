using System;
using System.IO;
using System.Linq;
using LibHac.Common;
using LibHac.Fs;
using LibHac.Fs.Fsa;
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

          packagetool list    <prod.keys> <package>...               content list and RomFS file list
          packagetool survey  <prod.keys or ""> <package>...         what each file is and the titles it holds
          packagetool exefs   <prod.keys> <out folder> <package>... writes the merged ExeFS and control data
          packagetool extract <prod.keys> <out folder> <romfs glob> <package>...
        """);
    return 0;
}

if (args[0] == "survey")
{
    foreach (string file in args[2..])
    {
        PackageSurvey survey = new(args[1], file);
        Console.WriteLine($"{survey.Form} {string.Join(' ', survey.Titles.Select(title => title.ToString("X16")))} {Path.GetFileName(file)}");
    }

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

if (args[0] == "exefs")
{
    WriteFiles(game.OpenExecutables(), "*", Path.Combine(args[2], "exefs"));
    WriteFiles(game.Control!.OpenFileSystem(NcaSectionType.Data, IntegrityCheckLevel.None), "*", Path.Combine(args[2], "control"));
}
else
{
    using RomFsFileSystem romFs = new(game.OpenRomFs());

    WriteFiles(romFs, args[3], args[2]);
}

return 0;

static void WriteFiles(IFileSystem files, string names, string folder)
{
    Directory.CreateDirectory(folder);

    foreach (DirectoryEntryEx entry in files.EnumerateEntries("/", names, SearchOptions.RecurseSubdirectories))
    {
        if (entry.Type != DirectoryEntryType.File)
        {
            continue;
        }

        using UniqueRef<IFile> file = new();
        files.OpenFile(ref file.Ref, entry.FullPath.ToU8Span(), OpenMode.Read).ThrowIfFailure();
        string target = Path.Combine(folder, entry.Name);
        using FileStream output = File.Create(target);
        file.Get.AsStream().CopyTo(output);
        Console.WriteLine(target);
    }
}
