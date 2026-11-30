use v5.36;
use Test::More;
use Archive::Tar;
use Cwd qw(abs_path getcwd);
use Digest::SHA qw(sha256_hex);
use File::Path qw(make_path);
use File::Temp qw(tempdir);
use IPC::Open3;
use Symbol qw(gensym);

sub write_file ($path,$data) { open my $f,'>:raw',$path or die $!; print {$f} $data; close $f or die $!; }
sub read_file ($path) { open my $f,'<:raw',$path or die $!; local $/; return <$f>; }
my $dist=abs_path('tools/dist.pl');
my $cwd=getcwd();
END { chdir $cwd if defined $cwd; }
my $root=tempdir(CLEANUP=>1);
chdir $root or die $!;
make_path('include','personal');
write_file('source.c',"/* synthetic public fixture */\n");
write_file('personal/private.bmp','private fixture, never part of the archive');
my $manifest="MANIFEST\ninclude/wrack.h\nsource.c\n";
write_file('MANIFEST',$manifest);
local $ENV{SOURCE_DATE_EPOCH}=0;
sub build () {
    my $err=gensym;
    my $pid=open3(my $in,my $out,$err,$^X,$dist);
    close $in;
    my $stdout=do { local $/; <$out> } // '';
    my $stderr=do { local $/; <$err> } // '';
    waitpid $pid,0;
    return ($?,$stdout.$stderr);
}
for my $version ('0.1.0','0.1.0-rc.1','0.1.0-rc.12') {
    write_file('include/wrack.h',"#define WR_VERSION \"$version\"\n");
    my ($status,$log)=build();
    is($status,0,"$version archive builds") or diag $log;
    my $path="dist/wrack-$version.tar.gz";
    my $bytes=read_file($path);
    is(read_file("$path.sha256"),sha256_hex($bytes)."  wrack-$version.tar.gz\n",'checksum names and hashes the exact archive');
    my $tar=Archive::Tar->new($path,1);
    is_deeply([sort $tar->list_files],[map { "wrack-$version/$_" } sort split /\n/,$manifest],
        'archive includes exactly the manifest, with a versioned root');
    is($tar->get_content("wrack-$version/source.c"),read_file('source.c'),'source contents preserved');
    ($status,$log)=build();
    is($status,0,'repeated build succeeds') or diag $log;
    is(read_file($path),$bytes,'same source and epoch produce identical archive bytes');
}
for my $version ('0.1.0-rc.0','0.1.0-rc.','0.1.0/../../outside') {
    write_file('include/wrack.h',"#define WR_VERSION \"$version\"\n");
    my ($status,$log)=build();
    isnt($status,0,"invalid version $version rejected");
    like($log,qr/cannot find version/,'version failure is explained');
}
write_file('include/wrack.h',"#define WR_VERSION \"0.1.0-rc.1\"\n");
for my $entry ('personal/private.bmp','../outside','source.c') {
    write_file('MANIFEST',$manifest."$entry\n");
    my ($status,$log)=build();
    isnt($status,0,"unsafe or duplicate manifest entry $entry rejected");
    like($log,qr/(?:invalid manifest path|duplicate manifest entry)/,'manifest failure is explained');
}
symlink 'personal/private.bmp','public.bmp' or die $!;
write_file('MANIFEST',$manifest."public.bmp\n");
my ($status,$log)=build();
isnt($status,0,'symlink to private data refused');
like($log,qr/not a regular source file/,'symlink failure is explained');
chdir $cwd or die $!;
done_testing;
