#!/usr/bin/env perl
use v5.36;
use Archive::Tar;
use File::Path qw(make_path);
use Digest::SHA qw(sha256_hex);
use IO::Compress::Gzip qw(gzip $GzipError);

die "usage: $0\n" if @ARGV;
sub read_file ($path) {
    open my $f,'<:raw',$path or die "$path: $!\n";
    local $/; return <$f>;
}
my ($version)=read_file('include/wrack.h') =~ /^#define WR_VERSION "([0-9]+\.[0-9]+\.[0-9]+(?:-rc\.[1-9][0-9]*)?)"$/m;
die "cannot find version\n" unless defined $version;
my @files=grep { length && !/^#/ } split /\n/,read_file('MANIFEST');
my %seen;
my $tar=Archive::Tar->new;
my $epoch=$ENV{SOURCE_DATE_EPOCH};
die "SOURCE_DATE_EPOCH must be a nonnegative integer\n" if defined($epoch) && $epoch !~ /\A[0-9]+\z/;
for my $path (sort @files) {
    die "invalid manifest path: $path\n" unless $path =~ m{\A[.a-zA-Z0-9_/-]+\z}
        && $path !~ m{(?:\A/|(?:\A|/)\.\.(?:/|\z)|\A(?:build|dist|personal|\.git|\.aws|\.agents|\.codex)(?:/|\z))};
    die "duplicate manifest entry: $path\n" if $seen{$path}++;
    die "not a regular source file: $path\n" unless -f $path && !-l $path;
    $tar->add_data("wrack-$version/$path",read_file($path),
        {mode=>-x $path ? 0755 : 0644,uid=>0,gid=>0,uname=>'root',gname=>'root',mtime=>$epoch // (stat($path))[9]});
}
make_path('dist');
my $archive="dist/wrack-$version.tar.gz";
my $raw=$tar->write;
gzip \$raw=>$archive,Time=>$epoch // 0,Name=>'' or die "cannot write $archive: $GzipError\n";
open my $sum,'>',"$archive.sha256" or die $!;
print {$sum} sha256_hex(read_file($archive)),"  wrack-$version.tar.gz\n";
close $sum or die $!;
say "$archive: ",scalar(@files)," source files (MANIFEST only)";
