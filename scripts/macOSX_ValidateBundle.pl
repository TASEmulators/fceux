#!/usr/bin/perl

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Basename qw(dirname);
use File::Find qw(find);

my ($bundle) = @ARGV;
die "Usage: $0 /path/to/fceux.app\n" unless @ARGV == 1 && -d $bundle;
my $app = abs_path($bundle);
my $main = "$app/Contents/MacOS/fceux";
my $arch = command_output('uname', '-m');
chomp $arch;

my %images;
find({ no_chdir => 1, wanted => sub {
   return if -l $_ || !-f _;
   return unless command_output('file', '-b', $_) =~ /\bMach-O\b/;
   $images{$_} = load_commands($_);
}}, "$app/Contents");
die "Missing Mach-O executable: $main\n" unless $images{$main} && $images{$main}{executable};

my (%visited, %reached, %errors, %loading);
scan($main, $main);
for my $file (sort keys %images)
{
   next if $file eq $main;
   scan($file, $file) if $images{$file}{executable};
}

# Qt loads plugins dynamically, so they may not be reachable from an executable's load commands.
my @main_rpaths = runpaths($main, $main);
for my $file (sort keys %images)
{
   scan($file, $main, @main_rpaths) unless $reached{$file};
}

if (%errors)
{
   print STDERR "$_\n" for sort keys %errors;
   die "DMG bundle has invalid Mach-O dependencies\n";
}
printf "Validated dependencies of %d Mach-O files (%s)\n", scalar(keys %images), $arch;

sub command_output
{
   open(my $pipe, '-|', @_) or die "Cannot run $_[0]: $!\n";
   local $/;
   my $output = <$pipe>;
   close($pipe) or die "Command failed (@_): status $?\n";
   return $output // '';
}

sub load_commands
{
   my ($file) = @_;
   my $output = command_output('otool', '-arch', $arch, '-h', '-l', $file);
   die "Cannot read $arch Mach-O load commands: $file\n" unless $output =~ /^Load command \d+$/m;
   my (@deps, @rpaths);
   my ($header) = $output =~ /^\s*magic\s+cputype\s+cpusubtype\s+caps\s+filetype[^\n]*\n([^\n]+)/m;
   my $filetype = defined($header) ? (split(' ', $header))[4] : undef;
   die "Cannot read $arch Mach-O file type: $file\n" unless defined $filetype;
   while ($output =~ /^\s+cmd (LC_\w+)\n\s+cmdsize \d+\n\s+(?:path|name) (.+?) \(offset \d+\)$/mg)
   {
      my ($cmd, $path) = ($1, $2);
      push @rpaths, $path if $cmd eq 'LC_RPATH';
      push @deps, [$path, $cmd eq 'LC_LOAD_WEAK_DYLIB']
         if $cmd =~ /^LC_(?:LOAD_(?:WEAK_)?|REEXPORT_|LAZY_LOAD_|LOAD_UPWARD_)DYLIB$/;
   }
   return { deps => \@deps, rpaths => \@rpaths, executable => $filetype eq '2' };
}

sub expand_path
{
   my ($path, $file, $exe) = @_;
   $path =~ s{^\@loader_path(?=/|$)}{dirname($file)}e;
   $path =~ s{^\@executable_path(?=/|$)}{dirname($exe)}e;
   return $path;
}

sub runpaths
{
   my ($file, $exe) = @_;
   return map { expand_path($_, $file, $exe) } @{$images{$file}{rpaths}};
}

sub scan
{
   my ($file, $exe, @inherited) = @_;
   return if $loading{$file};
   local $loading{$file} = 1;
   my %seen;
   my @paths = grep { !$seen{$_}++ } runpaths($file, $exe), @inherited;
   return if $visited{join("\0", $file, $exe, @paths)}++;
   $reached{$file} = 1;

   for my $dep (@{$images{$file}{deps}})
   {
      my ($name, $weak) = @$dep;
      my ($relative) = $name =~ m{^\@rpath/(.+)$};
      my @candidates = defined($relative)
         ? map { "$_/$relative" } @paths
         : expand_path($name, $file, $exe);
      my $owner = substr($file, length($app) + 1);
      my $resolved;
      for my $candidate (@candidates)
      {
         next unless $candidate =~ m{^/};
         # System libraries may exist only in the dyld shared cache.
         if ($candidate =~ m{^/(?:usr/lib|System/Library)/} && $candidate !~ m{/\.\.(?:/|$)})
         {
            $resolved = 1;
            last;
         }
         next unless -f $candidate;
         my $target = abs_path($candidate);
         if (exists $images{$target})
         {
            scan($target, $exe, @paths);
         }
         else
         {
            $errors{"$owner: $name resolves outside the bundle or to a non-Mach-O file: $target"} = 1;
         }
         $resolved = 1;
         last;
      }
      if (!$resolved && !$weak)
      {
         my $searched = @candidates ? join(', ', @candidates) : '(no runpaths)';
         $errors{"$owner: unresolved $name (searched $searched)"} = 1;
      }
   }
}
