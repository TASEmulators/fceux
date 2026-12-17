#!/usr/bin/perl

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Basename qw(dirname basename);
use File::Glob qw(bsd_glob);
use File::Spec;

my $INSTALL_PREFIX="/tmp/fceux";

if ( $#ARGV >= 0 )
{
   $INSTALL_PREFIX=$ARGV[0];
}

if ( ! -d "$INSTALL_PREFIX")
{
   die "Error Invalid install prefix: $INSTALL_PREFIX\n";
}

print "INSTALL PREFIX: $INSTALL_PREFIX\n";

my $findResult = `find "$INSTALL_PREFIX" -d -name fceux.app`;

if ( $findResult ne "")
{
   $findResult =~ s/\n.*//s;
   $INSTALL_PREFIX=$findResult;
}
else
{
   $INSTALL_PREFIX="$INSTALL_PREFIX/fceux.app";
}
$INSTALL_PREFIX = abs_path($INSTALL_PREFIX);
die "Could not locate fceux.app\n" unless defined($INSTALL_PREFIX) && -d $INSTALL_PREFIX;
print "INSTALL PREFIX: $INSTALL_PREFIX\n";

# The Homebrew version of ffmpeg (and libarchive, etc.) references its own dependencies
# using paths relative to the Homebrew cellar, such as:
#   @loader_path/../../../../opt/zstd/lib/libzstd.1.dylib
# macdeployqt can miss these references and @rpath dependencies whose original
# runpaths no longer work after deployment. Bundle them and rewrite the load paths.
my $LIBPATH="$INSTALL_PREFIX/Contents/Frameworks";
my $FWREF='@executable_path/../Frameworks';

my @searchRoots = brewPrefixes();
my @queue = findMachOFiles($INSTALL_PREFIX);
my %seen = map { $_ => 1 } @queue;
my $file;

while ( defined( $file = shift @queue ) )
{
   fixFile($file);
}

verifyBundle();

system('codesign', '--force', '--deep', '--sign', '-', $INSTALL_PREFIX) == 0
   or die "Failed to re-sign app bundle: $INSTALL_PREFIX\n";

sub brewPrefixes
{
   my @roots;

   if ( defined($ENV{HOMEBREW_PREFIX}) && $ENV{HOMEBREW_PREFIX} ne "" )
   {
      push @roots, $ENV{HOMEBREW_PREFIX};
   }
   my $prefix = `brew --prefix 2>/dev/null`;
   chomp $prefix;
   if ( $prefix ne "" )
   {
      push @roots, $prefix;
   }
   push @roots, "/opt/homebrew", "/usr/local";

   my %uniq;
   return grep { -d $_ && !$uniq{$_}++ } @roots;
}

# Returns the Mach-O files under the requested bundle directories.
sub findMachOFiles
{
   my ($app, @dirs) = @_;
   @dirs = ("Contents/MacOS", "Contents/Frameworks", "Contents/PlugIns") unless @dirs;
   my @result;

   foreach my $dir (@dirs)
   {
      next if ( ! -d "$app/$dir" );

      open( my $fh, '-|', 'find', "$app/$dir", '-type', 'f' ) or die "Failed to run find: $!\n";
      while ( my $path = <$fh> )
      {
         chomp $path;
         my $desc = `file -b "$path"`;
         push @result, $path if ( $desc =~ m/Mach-O/ );
      }
      close($fh);
   }
   return @result;
}

sub getDeps
{
   my $file = $_[0];
   my @lines = split /\n/, `otool -L "$file"`;
   my @idLines = split /\n/, `otool -D "$file"`;
   my $id = $idLines[1];  # Only present for dylibs and frameworks
   my @deps;

   shift @lines;  # First line is the file name
   foreach my $line (@lines)
   {
      if ( $line =~ m/^\s+(\S.*?)\s+\(compatibility version/ )
      {
         if ( defined($id) && $1 eq $id )
         {
            $id = undef;  # Skip the library's own install name
            next;
         }
         push @deps, $1;
      }
   }
   return @deps;
}

sub isSystemOrResolved
{
   my ($file, $dep) = @_;

   return 1 if ( $dep =~ m{^/usr/lib/} || $dep =~ m{^/System/} );
   if ( $dep =~ m{^\Q$FWREF\E/(.+)$} )
   {
      return -f "$LIBPATH/$1";
   }

   if ( $dep =~ m{^\@loader_path/(.*)$} )
   {
      my $local = dirname($file) . "/$1";
      my $target = abs_path($local);
      return 1 if ( defined($target) && -f $target && index($target, "$INSTALL_PREFIX/") == 0 );
   }
   return 0;
}

# Locate the real library on the build machine that corresponds to a dependency reference
sub resolveSource
{
   my ($dep, $relative) = @_;
   my @candidates;

   if ( $dep =~ m{^/} )
   {
      push @candidates, $dep;
   }

   foreach my $root (@searchRoots)
   {
      if ( $dep =~ m{/opt/([^/]+)/(lib/.+)$} )
      {
         push @candidates, "$root/opt/$1/$2";
      }
      if ( $dep =~ m{/Cellar/([^/]+)/[^/]+/(lib/.+)$} )
      {
         push @candidates, "$root/opt/$1/$2";
      }
      push @candidates, "$root/lib/$relative";
      push @candidates, bsd_glob("$root/opt/*/lib/$relative");
   }

   foreach my $cand (@candidates)
   {
      return $cand if ( -f $cand );
   }
   return undef;
}

sub fixFile
{
   my $file = $_[0];

   print "CHECKING LIB DEPS: '$file'\n";

   # Libraries copied in by macdeployqt may still carry their original install name
   my @idLines = split /\n/, `otool -D "$file"`;
   if ( index($file, "$LIBPATH/") == 0 && defined($idLines[1]) && $idLines[1] !~ m{^\@(rpath|executable_path|loader_path)/} )
   {
      system('chmod', 'u+w', $file);
      system('install_name_tool', '-id', "$FWREF/" . basename($file), $file) == 0
         or die "Failed to set install name of $file\n";
   }

   foreach my $dep ( getDeps($file) )
   {
      next if ( isSystemOrResolved($file, $dep) );

      my $relative = basename($dep);
      my $framework;
      if ( $dep =~ m{^\@rpath/([^/]+\.framework)/Versions/[^/]+/[^/]+$} )
      {
         $framework = $1;
         $relative = substr($dep, length('@rpath/'));
      }
      my $dest = "$LIBPATH/$relative";

      if ( ! -f $dest )
      {
         my $src = resolveSource($dep, $relative);

         if ( !defined($src) )
         {
            die "Failed to locate dependency '$dep' of '$file'\n";
         }
         print "\tBUNDLING LIB: '$src'\n";

         system('mkdir', '-p', $LIBPATH) == 0 or die "Failed to create $LIBPATH\n";
         if ( defined($framework) )
         {
            # Keep the framework's versioned binary, symlinks, and signing resources together.
            my $sourceFramework = dirname(dirname(dirname($src)));
            system('ditto', $sourceFramework, "$LIBPATH/$framework") == 0
               or die "Failed to copy framework $sourceFramework\n";
            die "Framework copy did not provide '$dest'\n" unless -f $dest;
            foreach my $binary ( findMachOFiles($INSTALL_PREFIX, "Contents/Frameworks/$framework") )
            {
               push @queue, $binary unless $seen{$binary}++;
            }
         }
         else
         {
            system('cp', '-L', $src, $dest) == 0 or die "Failed to copy $src\n";
            system('chmod', 'u+w', $dest) == 0 or die "Failed to chmod $dest\n";
            system('install_name_tool', '-id', "$FWREF/$relative", $dest) == 0
               or die "Failed to set install name of $dest\n";
         }
      }
      my $target = abs_path($dest);
      push @queue, $target unless $seen{$target}++;

      my $link = $dep =~ m{^\@rpath/}
         ? '@loader_path/' . File::Spec->abs2rel($target, dirname($file))
         : "$FWREF/$relative";
      print "\tFIXING LIB LINK: '$dep' -> '$link'\n";
      system('chmod', 'u+w', $file) == 0 or die "Failed to chmod $file\n";
      system('install_name_tool', '-change', $dep, $link, $file) == 0
         or die "Failed to fix library dependency: $dep\n";
   }
}

# Fail the build if any library still references something outside of the bundle
sub verifyBundle
{
   my $bad = 0;

   foreach my $file ( findMachOFiles($INSTALL_PREFIX) )
   {
      foreach my $dep ( getDeps($file) )
      {
         next if ( isSystemOrResolved($file, $dep) );

         print "ERROR: '$file' has unresolved dependency '$dep'\n";
         $bad = 1;
      }
   }
   die "App bundle is not self contained\n" if ( $bad );
}
