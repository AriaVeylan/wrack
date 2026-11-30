use v5.36;
use Test::More;
use File::Temp qw(tempdir);
use IPC::Open3;
use Symbol qw(gensym);
use Cwd qw(abs_path);

my $wrack = $ENV{WRACK} // abs_path('build/wrack');
my $dir = tempdir(CLEANUP => 1);
sub write_file ($path, $bytes) { open my $f, '>:raw', $path or die "$path: $!"; print {$f} $bytes; close $f or die $!; }
sub read_file ($path) { open my $f, '<:raw', $path or die "$path: $!"; local $/; return <$f>; }
sub run ($input, @args) {
    my $err = gensym;
    my $pid = open3(my $in, my $out, $err, $wrack, @args);
    binmode $_ for ($in, $out, $err);
    print {$in} $input if defined $input;
    close $in;
    my $stdout = do { local $/; <$out> } // '';
    my $stderr = do { local $/; <$err> } // '';
    waitpid $pid, 0;
    return ($? >> 8, $stdout, $stderr);
}
my $pixels = join '', map { chr(($_*17 + int($_/7)) % 256) } 0..767;
my $bmp = 'BM' . pack('VvvV', 54+768+4, 0, 0, 54) . pack('VVVvvVVVVVV', 40,16,16,1,24,0,768,2835,2835,0,0) . $pixels . 'TAIL';
my $source = "$dir/in.bmp"; write_file($source,$bmp);
my ($version)=read_file('include/wrack.h') =~ /^#define WR_VERSION "([^"]+)"$/m;
my ($code,$out,$err) = run(undef,'--version'); is($code,0,'version exits successfully'); is($out,"wrack $version\n",'version includes the full release identifier');
($code,$out,$err) = run(undef,'inspect',$source); is($code,0,'inspect bitmap'); like($out,qr/data\s+\[54, 822\)/,'BMP payload boundaries');
($code,$out,$err) = run($bmp,'-q','-e','xor mask=255','-'); is($code,0,'stdin to stdout'); is($err,'','quiet binary pipeline');
is(length($out),length($bmp),'length preserved'); is(substr($out,0,54),substr($bmp,0,54),'header preserved'); is(substr($out,-4),'TAIL','trailer preserved');
is(substr($out,54,768),$pixels ^. ("\xff" x 768),'known bytewise result');
my $destination = "$dir/output.bmp";
($code,$out,$err) = run(undef,'-p','ghost',$source,'-o',$destination); is($code,0,'preset to named file'); is($out,'','no binary stdout with -o');
is(read_file($source),$bmp,'input unchanged'); my $first = read_file($destination);
($code,$out,$err) = run(undef,'-p','acid',$source,'-o',$destination); isnt($code,0,'existing output refused'); like($err,qr/--force/,'replacement is explicit'); is(read_file($destination),$first,'failed write leaves output intact');
($code,$out,$err) = run(undef,'-p','acid',$source,'-o',$destination,'--force'); is($code,0,'explicit replacement'); isnt(read_file($destination),$first,'replacement changed output');
my $recipe = "$dir/style.wrack";
($code,$out,$err) = run($bmp,'-q','--seed','42','--range','10%:90%','-e','bitrot probability=0.2','--save-recipe',$recipe,'-'); is($code,0,'save assembled recipe'); my $expected=$out;
($code,$out,$err) = run($bmp,'-q','-r',$recipe,'-'); is($code,0,'load recipe'); is($out,$expected,'saved recipe reproduces output');
($code,$out,$err) = run($bmp,'-q','--range','100:150','-e','xor mask=255','-'); is($code,0,'byte region'); is(substr($out,0,154),substr($bmp,0,154),'prefix outside selection preserved'); is(substr($out,204),substr($bmp,204),'suffix outside selection preserved');
($code,$out,$err) = run("arbitrary\x00bytes",'-q','--offset','4','-e','reverse','-'); is($code,0,'explicit offset for arbitrary data'); is($out,'arbi'.reverse("trary\x00bytes"),'offset respected');
($code,$out,$err) = run('arbitrary','-q','--unsafe','-e','reverse','-'); is($code,0,'unsafe arbitrary file'); is($out,'yrartibra','all bytes editable');
($code,$out,$err) = run('arbitrary','-e','reverse','-'); isnt($code,0,'unknown formats refused'); is($out,'','no partial output');
($code,$out,$err) = run($bmp,'--unsafe','--offset','1','-e','reverse','-'); isnt($code,0,'conflicting protection rejected');
($code,$out,$err) = run($bmp,'--max-bytes','32','-e','reverse','-'); isnt($code,0,'input size cap'); is($out,'','oversized file does not publish');
($code,$out,$err) = run($bmp,'--max-bytes',length($bmp),'-q','-e','reverse','-'); is($code,0,'exact size limit accepted');
($code,$out,$err) = run($bmp,'-e','invert','--range','900:1000','-e','reverse','-'); isnt($code,0,'out of bounds range rejected'); is($out,'','transactional failure gives no binary output');
($code,$out,$err) = run(undef,'-p','echo',$source,'-o',"$dir/dry.bmp",'--dry-run'); is($code,0,'dry run'); ok(!-e "$dir/dry.bmp",'dry run creates no output'); like($err,qr/dry run/,'dry run diagnostics');
write_file("$dir/second.bmp",$bmp);
($code,$out,$err) = run(undef,'-p','bitrot','--out-dir',"$dir/batch",$source,"$dir/second.bmp"); is($code,0,'batch inputs'); ok(-f "$dir/batch/in.wracked.bmp" && -f "$dir/batch/second.wracked.bmp",'batch names');
($code,$out,$err) = run(undef,'-p','echo','--out-dir',"$dir/batch2",$source,$source); isnt($code,0,'batch collision detected'); ok(!-e "$dir/batch2/in.wracked.bmp",'collision detected before any output');
write_file("$dir/in.wracked.bmp",$bmp);
($code,$out,$err) = run(undef,'-p','echo','--out-dir',$dir,'--force',$source,"$dir/in.wracked.bmp"); isnt($code,0,'batch refuses to overwrite another input'); is(read_file("$dir/in.wracked.bmp"),$bmp,'batch input preserved even with --force');
($code,$out,$err) = run(undef,'-p','echo',$source,"$dir/second.bmp"); isnt($code,0,'multiple stdout images refused');
write_file("$dir/bad.wrack","echo\nbogus\n");
($code,$out,$err) = run(undef,'-r',"$dir/bad.wrack",$source); isnt($code,0,'invalid recipe rejected'); like($err,qr/line 2/,'recipe line diagnostic');
($code,$out,$err) = run(undef,'-e','gain amount=nan',$source); isnt($code,0,'NaN rejected');
($code,$out,$err) = run(undef,'tui',$source); isnt($code,0,'TUI refuses non-terminal IO');
($code,$out,$err) = run(undef,'effects'); is($code,0,'effect reference'); like($out,qr/chebyshev.*phaser.*wah/s,'core sample effects listed');
($code,$out,$err) = run(undef,'--list-effects'); is($code,0,'effect list option needs no input'); like($out,qr/reverse.*Reverse bytes/,'reverse is discoverable');
($code,$out,$err) = run(undef,'--effect-help','echo'); is($code,0,'single-effect help'); like($out,qr/delay=20/,'effect help includes defaults');
($code,$out,$err) = run(undef,'effects','reverse'); is($code,0,'effect detail subcommand'); like($out,qr/no parameters/,'reverse needs no parameters');
($code,$out,$err) = run(undef,'--effect-help','unknown'); isnt($code,0,'unknown effect help is an error');
my @new_effects=qw(reverb delay amplify compressor pitch notch shelf chorus flanger);
for my $effect (@new_effects) {
    ($code,$out,$err) = run(undef,'--effect-help',$effect);
    is($code,0,"$effect help available without input"); like($out,qr/^\Q$effect\E \[samples\]/,"$effect is a registered sample effect");
    like($out,qr/=.+\(.+\.\..+\)/,"$effect help lists defaults and bounds");
}
my $audio_recipe="$dir/audio.wrack";
($code,$out,$err) = run($bmp,'-q','--codec','alaw','--range','12:700',
    (map { ('-e',$_) } @new_effects),'--save-recipe',$audio_recipe,'-');
is($code,0,'new DSP chain works in a binary pipeline'); my $audio_result=$out;
is(length($out),length($bmp),'DSP chain retains file length');
is(substr($out,0,66),substr($bmp,0,66),'DSP chain preserves header and selection prefix');
is(substr($out,754),substr($bmp,754),'DSP chain preserves suffix and trailer');
($code,$out,$err) = run($bmp,'-q','-r',$audio_recipe,'-');
is($code,0,'new DSP recipe reloads'); is($out,$audio_result,'new DSP recipe replays byte-for-byte');
($code,$out,$err) = run($bmp,'--rate','1000','-e','reverse','-e','notch frequency=500','-');
isnt($code,0,'Nyquist violation fails'); is($out,'','frequency failure publishes no partial image'); like($err,qr/Nyquist/,'frequency error explains interpretation-rate limit');
($code,$out,$err) = run(undef,'--list-codecs'); is($code,0,'codec list'); like($out,qr/s16be/,'codecs listed');
($code,$out,$err) = run(undef,'--list-presets'); is($code,0,'preset list'); like($out,qr/ghost/,'presets listed');
($code,$out,$err) = run($bmp,'-q','-e','buffer 1 10:20','-e','use 1','-e','reverse','-'); is($code,0,'recipe buffer works from CLI');
is(substr($out,64,10),reverse(substr($bmp,64,10)),'buffer targets exact payload region');
($code,$out,$err) = run($bmp,'-q','-e','use 9','-e','reverse','-'); isnt($code,0,'uninitialized buffer refused'); is($out,'','bad buffer produces no output');
for my $help (['--help'],['-h'],['help'],['--help-text'],['tui','--help']) {
    ($code,$out,$err)=run(undef,@$help);
    is($code,0,"@$help works without an image or terminal");
    like($out,qr/--repeat N/,"@$help lists repeat");
    unlike($out,qr/\e\[/,"@$help uses plain text when piped");
}
($code,$out,$err)=run($bmp,'-q','--codec','u8','--rate','1000','--buffer','1 10ms:20smpl','--use','1',
    '-e','bias amount=0.125','--range','100:120','--codec','alaw','--repeat','3','--save-recipe',"$dir/repeated.wrack",'-');
is($code,0,'time/sample buffers and repeat work from CLI');
my $repeated=$out;
($code,$out,$err)=run($bmp,'-q','--progress','-r',"$dir/repeated.wrack",'-');
is($code,0,'CLI progress works with repeat'); is($out,$repeated,'progress leaves binary stdout unchanged');
like($err,qr/effect 4\/4 bias 100%/,'progress counts repeated applications');
($code,$out,$err)=run(undef,'inspect','-e','reverse',$source);
isnt($code,0,'inspect rejects processing options instead of ignoring them');
($code,$out,$err)=run($bmp,'-q','--codec','u8','--range','10:20',(map { ('-e','bias amount=0.125') } 1..4),'-');
is($out,$repeated,'repeat retains the prior target and codec after settings change');
($code,$out,$err)=run($bmp,'-q','-r',"$dir/repeated.wrack",'-');
is($code,0,'recipe with time units and repeat reloads'); is($out,$repeated,'new directives replay exactly');
write_file("$dir/empty.wrack","# deliberately empty\n");
($code,$out,$err)=run($bmp,'-q','-r',"$dir/empty.wrack",'-');
is($code,0,'empty exported recipe is a valid identity'); is($out,$bmp,'empty recipe preserves bytes');
($code,$out,$err)=run($bmp,'-q','-e','off reverse','-');
is($code,0,'entirely bypassed recipe is valid'); is($out,$bmp,'bypassed recipe preserves bytes');
for my $target ($source,"$dir/./in.bmp") {
    ($code,$out,$err)=run(undef,'-e','reverse','--save-recipe',$target,'--force',$source);
    isnt($code,0,'recipe cannot replace its unread image input'); is(read_file($source),$bmp,'recipe collision preserves input');
}
link $source,"$dir/input-alias.bmp" or die $!;
($code,$out,$err)=run(undef,'-e','reverse','--save-recipe',"$dir/input-alias.bmp",'--force',$source);
isnt($code,0,'hard-linked recipe/input alias rejected'); is(read_file($source),$bmp,'hard-linked input preserved');
($code,$out,$err)=run(undef,'-e','reverse','--save-recipe',"$dir/same.out",'-o',"$dir/./same.out",'--force',$source);
isnt($code,0,'image/recipe output aliases rejected before creation'); ok(!-e "$dir/same.out",'collision publishes neither output');
($code,$out,$err)=run(undef,'-e','reverse','--save-recipe',"$dir/newbatch/./in.wracked.bmp",'-d',"$dir/newbatch",'--force',$source);
isnt($code,0,'recipe cannot collide with derived batch output'); ok(!-e "$dir/newbatch/in.wracked.bmp",'batch recipe collision publishes nothing');
my @temps = glob "$dir/*.tmp.*"; is(scalar @temps,0,'atomic writes leave no temporary files');
done_testing;
