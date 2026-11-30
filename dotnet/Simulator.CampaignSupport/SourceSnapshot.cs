using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
namespace Simulator.CampaignSupport;

/// <summary>One observed source file; hashes describe actual working-tree bytes.</summary>
public sealed record SnapshotEntry(string RelativePath,string Sha256,long Length);
/// <summary>Verified Git working-tree snapshot, including dirty nonignored inputs.</summary>
public sealed record SnapshotManifest(IReadOnlyDictionary<string,string> Hashes);

/// <summary>Snapshots Git build inputs without a language/directory whitelist.</summary>
/// <remarks>Ignored untracked inputs, submodules and reparse points are not
/// silently imported. Visible races are detected; this is not an OS transaction.
/// Partial destinations are retained after failure and must never be called valid.</remarks>
public static class SourceSnapshot
{
 const int MaxFiles=20000,MaxInventoryChars=4*1024*1024,MaxFileBytes=32*1024*1024;
 const long MaxTotalBytes=256L*1024*1024;
 static StringComparison Comparison=>OperatingSystem.IsWindows()?StringComparison.OrdinalIgnoreCase:StringComparison.Ordinal;
 static StringComparer Names=>OperatingSystem.IsWindows()?StringComparer.OrdinalIgnoreCase:StringComparer.Ordinal;

 /// <summary>Parses NUL-delimited Git paths; rejects aliases, metadata and escapes.</summary>
 public static IReadOnlyList<string> ParseInventory(string root,string text)
 {
  root=Root(root);
  if(text.Length>MaxInventoryChars)throw new InvalidDataException("Source inventory exceeds bound.");
  if(text.Length==0)return Array.Empty<string>();
  if(text[^1]!='\0')throw new InvalidDataException("Git inventory lacks its NUL terminator.");
  var paths=text[..^1].Split('\0');if(paths.Length>MaxFiles)throw new InvalidDataException("Source file-count bound.");
  var seen=new HashSet<string>(Names);
  foreach(var path in paths){
   if(string.IsNullOrEmpty(path)||path.Contains('\\')||Path.IsPathRooted(path)||
      (path.Length>=2&&char.IsAsciiLetter(path[0])&&path[1]==':'))throw new InvalidDataException("Invalid relative source path.");
   var parts=path.Split('/');
   if(parts.Any(p=>p.Length==0||p is "." or ".."||p.Equals(".git",Comparison)||p.IndexOfAny(Path.GetInvalidFileNameChars())>=0))
    throw new InvalidDataException("Invalid source path component.");
   var full=Path.GetFullPath(Path.Combine(root,path));
   if(!full.StartsWith(root+Path.DirectorySeparatorChar,Comparison)||!seen.Add(path))throw new InvalidDataException("Source path escape or collision.");
  }
  return paths.OrderBy(p=>p,StringComparer.Ordinal).ToArray();
 }

 /// <summary>Lists tracked and nonignored untracked regular files. Deleted tracked
 /// files remain deleted; links/submodules fail explicitly rather than dereference.</summary>
 public static async Task<IReadOnlyList<string>> EnumerateAsync(string root,CancellationToken cancellation=default)
 {
  root=Root(root);var start=new ProcessStartInfo("git"){WorkingDirectory=root,UseShellExecute=false,CreateNoWindow=true,
   RedirectStandardOutput=true,RedirectStandardError=true,StandardOutputEncoding=new UTF8Encoding(false,true)};
  foreach(var arg in new[]{"-c","safe.directory="+root,"ls-files","-z","--cached","--others","--exclude-standard"})start.ArgumentList.Add(arg);
  using var process=Process.Start(start)??throw new IOException("Git source inventory did not start.");
  using var deadline=CancellationTokenSource.CreateLinkedTokenSource(cancellation);deadline.CancelAfter(TimeSpan.FromSeconds(15));
  async Task<string> Read(StreamReader reader,int limit){var buffer=new char[4096];var text=new StringBuilder();int n;
   while((n=await reader.ReadAsync(buffer.AsMemory(),deadline.Token))>0){if(text.Length+n>limit)throw new IOException("Git inventory stream exceeds bound.");text.Append(buffer,0,n);}return text.ToString();}
  var stdout=Read(process.StandardOutput,MaxInventoryChars);var stderr=Read(process.StandardError,65536);
  try{await Task.WhenAll(stdout,stderr,process.WaitForExitAsync(deadline.Token));}
  catch{if(!process.HasExited)process.Kill(true);await process.WaitForExitAsync(CancellationToken.None);throw;}
  if(process.ExitCode!=0)throw new IOException("Git source inventory failed: "+await stderr);
  var paths=ParseInventory(root,await stdout);var files=new List<string>();
  foreach(var path in paths){cancellation.ThrowIfCancellationRequested();if(RegularFile(root,path))files.Add(path);}
  return files;
 }

 /// <summary>Checks that Cargo's entire resolved local-package and target input
 /// closure is represented. Registry packages remain the pinned Cargo cache's job.</summary>
 public static void ValidateCargoInputs(string root,IReadOnlyList<string> files,string metadata)
 {
  root=Root(root);var names=new HashSet<string>(files,Names);
  using var document=JsonDocument.Parse(metadata);
  var local=0;
  foreach(var package in document.RootElement.GetProperty("packages").EnumerateArray()){
   if(package.GetProperty("source").ValueKind!=JsonValueKind.Null)continue;
   local++;
   void Require(string full){var relative=Path.GetRelativePath(root,Path.GetFullPath(full)).Replace('\\','/');
    ParseInventory(root,relative+'\0');if(!names.Contains(relative))throw new InvalidDataException("Local Cargo input missing from Git inventory: "+relative);}
   Require(package.GetProperty("manifest_path").GetString()??throw new InvalidDataException("Missing Cargo manifest path."));
   foreach(var target in package.GetProperty("targets").EnumerateArray())Require(target.GetProperty("src_path").GetString()??throw new InvalidDataException("Missing Cargo target path."));
  }
  if(local==0)throw new InvalidDataException("Cargo metadata contains no local package.");
 }

 /// <summary>Copies one consistent byte set into fresh/empty destinations and
 /// rechecks names, source hashes and both copies. Observer runs synchronously
 /// after each complete file or failed write attempt, retaining intended source
 /// hashes for partial copies. Only the returned manifest is verified.</summary>
 public static async Task<SnapshotManifest> CaptureAsync(string root,IReadOnlyList<string> destinations,string cargoMetadata,
  Action<SnapshotEntry>? observer=null,CancellationToken cancellation=default)
 {
  root=Root(root);if(destinations.Count==0)throw new ArgumentException("At least one snapshot destination required.",nameof(destinations));
  var targets=destinations.Select(Path.GetFullPath).ToArray();var distinct=new HashSet<string>(Names);
  foreach(var target in targets){if(!distinct.Add(target)||target.Equals(root,Comparison)||root.StartsWith(target+Path.DirectorySeparatorChar,Comparison))throw new IOException("Overlapping snapshot destination.");
   if(!Directory.Exists(target)||Directory.EnumerateFileSystemEntries(target).Any()||(File.GetAttributes(target)&FileAttributes.ReparsePoint)!=0)throw new IOException("Snapshot destination must be an existing empty regular directory.");}
  var files=await EnumerateAsync(root,cancellation);ValidateCargoInputs(root,files,cargoMetadata);
  var hashes=new SortedDictionary<string,string>(StringComparer.Ordinal);long total=0;
  foreach(var path in files){cancellation.ThrowIfCancellationRequested();var source=Path.Combine(root,path);var bytes=ReadBounded(source);
   total+=bytes.LongLength;if(total>MaxTotalBytes)throw new IOException("Source snapshot total-size bound.");
   var hash=Convert.ToHexStringLower(SHA256.HashData(bytes));
   try { foreach(var destination in targets){var target=Path.Combine(destination,path);EnsureDirectory(Path.GetDirectoryName(target)!);
    using var stream=new FileStream(target,FileMode.CreateNew,FileAccess.Write,FileShare.None);stream.Write(bytes);} }
   finally {observer?.Invoke(new(path,hash,bytes.LongLength));}
   hashes.Add(path,hash);
  }
  var after=await EnumerateAsync(root,cancellation);
  if(!files.SequenceEqual(after,StringComparer.Ordinal))throw new IOException("Source inventory changed during capture.");
  foreach(var (path,hash) in hashes){cancellation.ThrowIfCancellationRequested();
   if(!RegularFile(root,path)||Convert.ToHexStringLower(SHA256.HashData(ReadBounded(Path.Combine(root,path))))!=hash)throw new IOException("Source changed during capture: "+path);
   foreach(var destination in targets)if(!RegularFile(destination,path)||Convert.ToHexStringLower(SHA256.HashData(ReadBounded(Path.Combine(destination,path))))!=hash)throw new IOException("Snapshot copy changed: "+path);
  }
  return new(new ReadOnlyDictionary<string,string>(hashes));
 }
 static string Root(string root){root=Path.TrimEndingDirectorySeparator(Path.GetFullPath(root));if(!Directory.Exists(root))throw new DirectoryNotFoundException(root);return root;}
 static bool RegularFile(string root,string relative){var current=root;var parts=relative.Split('/');
  for(var i=0;i<parts.Length;i++){current=Path.Combine(current,parts[i]);FileAttributes attributes;
   try{attributes=File.GetAttributes(current);}catch(FileNotFoundException){return false;}catch(DirectoryNotFoundException){return false;}
   if((attributes&FileAttributes.ReparsePoint)!=0)throw new IOException("Linked source input is unsupported: "+relative);
   if(i==parts.Length-1&&(attributes&FileAttributes.Directory)!=0)throw new IOException("Directory/submodule source input is unsupported: "+relative);
  }return true;
 }
 static byte[] ReadBounded(string path){using var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
  if(stream.Length>MaxFileBytes)throw new IOException("Source file-size bound: "+path);var bytes=new byte[(int)stream.Length];stream.ReadExactly(bytes);
  if(stream.ReadByte()!=-1)throw new IOException("Source file grew while reading: "+path);return bytes;
 }
 static void EnsureDirectory(string path){if(Directory.Exists(path))return;var parent=Path.GetDirectoryName(path)??throw new IOException("Missing destination parent.");
  if(!Directory.Exists(parent))EnsureDirectory(parent);Directory.CreateDirectory(path);
 }
}
