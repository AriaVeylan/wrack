#!/usr/bin/env perl
use v5.36;
use Archive::Tar;
use Cwd qw(abs_path getcwd);
use File::Temp qw(tempdir);
use File::Find;
use Text::ParseWords qw(shellwords);

die "usage: $0\n" if @ARGV;
open my $header,'<','include/wrack.h' or die $!;
my ($version)=do { local $/; <$header> } =~ /^#define WR_VERSION "([0-9]+\.[0-9]+\.[0-9]+(?:-rc\.[1-9][0-9]*)?)"$/m;
die "cannot find version\n" unless $version;
my $archive=abs_path("dist/wrack-$version.tar.gz");
die "run make dist first\n" unless $archive;
my $cwd=getcwd();
END { chdir $cwd if defined $cwd; }
my $root=tempdir(CLEANUP=>1);
my $tar=Archive::Tar->new($archive,1);
for my $f ($tar->get_files) {
    die "unexpected archive member\n" unless $f->is_file && $f->full_path =~ m{\Awrack-\Q$version\E/[.a-zA-Z0-9_/-]+\z}
        && $f->full_path !~ m{(?:/\.\./|/(?:personal|build|dist|\.git|\.aws|\.agents|\.codex)/)};
}
chdir $root or die $!; $tar->extract or die "extract failed\n";
chdir "wrack-$version" or die $!;
sub run (@args) { system @args; die "@args failed ($?)\n" if $?; }
# Do not inherit a parent make jobserver/relative build directory into the copy.
delete @ENV{qw(MAKEFLAGS MFLAGS MAKEOVERRIDES)};
run('make','-j2','test');
run('make','-j2','BUILD=build/cli','TUI=0','test');
# User-supplied flags must retain the project's includes, TUI define and libraries.
run('make','-j2','BUILD=build/flags','CPPFLAGS=-DNDEBUG','CFLAGS=-O2 -g -fstack-protector-strong',
    'LDFLAGS=-Wl,-z,relro,-z,now','LDLIBS=','test');
run('make','demo');
my $stage="$root/stage with spaces";
run('make',"DESTDIR=$stage",'PREFIX=/usr','install');
for my $file (qw(bin/wrack include/wrack.h lib/libwrack.a lib/libwrack.so share/man/man1/wrack.1 share/doc/wrack/LICENSE share/wrack/recipes/repeated.wrack)) {
    die "missing installed $file\n" unless -f "$stage/usr/$file";
}
run("$stage/usr/bin/wrack",'--version');
run("$stage/usr/bin/wrack",'--help-text');
my @cc=shellwords($ENV{CC} // 'cc');
my $standard=$ENV{CSTD} // '-std=c23';
run(@cc,$standard,"-I$stage/usr/include",'examples/embed.c',"$stage/usr/lib/libwrack.a",'-lm','-o',"$root/embed-static");
run("$root/embed-static");
run(@cc,$standard,"-I$stage/usr/include",'examples/embed.c',"-L$stage/usr/lib",'-lwrack','-lm',"-Wl,-rpath,$stage/usr/lib",'-o',"$root/embed-shared");
run("$root/embed-shared");
run('make',"DESTDIR=$stage",'PREFIX=/usr','uninstall');
my @left; find({no_chdir=>1,wanted=>sub { push @left,$File::Find::name if -f $_ }},$stage);
die "uninstall left files: @left\n" if @left;
chdir $cwd or die $!;
say 'distcheck: archive builds, tests, embeds, installs, and uninstalls cleanly';
