use v5.36;
use Test::More;
use File::Temp qw(tempdir);
use IPC::Open3;
use IO::Select;
use Symbol qw(gensym);
use Time::HiRes qw(time);
use Cwd qw(abs_path);
use MIME::Base64 qw(decode_base64);
use Digest::SHA qw(sha256_hex);
use Compress::Zlib qw(uncompress crc32);

local $ENV{WRACK_PREVIEW}='text';
local $ENV{WRACK_PREVIEW_REFRESH}='deferred';

plan skip_all => 'built without ncurses' if defined($ENV{WRACK_TUI}) && !$ENV{WRACK_TUI};
my ($script) = grep { -x $_ } map { "$_/script" } split /:/, $ENV{PATH};
plan skip_all => 'util-linux script is needed for the PTY test' unless $script && $^O eq 'linux';
my $wrack = $ENV{WRACK} // abs_path('build/wrack');
my $dir = tempdir(CLEANUP => 1);
my ($input,$output,$recipe,$replay) = map { "$dir/$_" } qw(input.pgm result.pgm style.wrack replay.pgm);
my $header = "P5\n64 64\n255\n";
my $pixels = join('',map { chr($_ % 256) } 0..4095);
open my $f,'>:raw',$input or die $!; print {$f} $header,$pixels; close $f;
sub read_file ($path) { open my $f,'<:raw',$path or die $!; local $/; return <$f>; }
sub write_file ($path,$text) { open my $f,'>:raw',$path or die $!; print {$f} $text; close $f; }
sub quote_shell ($s) { $s =~ s/'/'\\''/g; return "'$s'"; }
sub session ($name,$keys,@args) {
    my $rows=$ENV{WRACK_TEST_ROWS} // 32; my $cols=$ENV{WRACK_TEST_COLS} // 110;
    my $cwd=$ENV{WRACK_TEST_CWD} // $dir;
    my $isig=($ENV{WRACK_TEST_ISIG} // 1) ? 'isig' : '-isig';
    my $launch=join(' ',map { quote_shell($_) } ($wrack,'tui',$input,@args));
    my $command='cd ' . quote_shell($cwd) . " && stty rows $rows cols $cols $isig intr '^C' && ";
    if ($ENV{WRACK_TEST_TTY_RESTORE}) {
        $command.='stty -g > ' . quote_shell("$dir/tty-before") . ' && ' . $launch
            . '; wrack_test_exit=$?; stty -g > ' . quote_shell("$dir/tty-after") . '; exit "$wrack_test_exit"';
    } else { $command.='exec ' . $launch; }
    local $ENV{TERM} = 'xterm-256color';
    my $stderr = gensym;
    my $pid = open3(my $in,my $out,$stderr,$script,'-q','-e','-c',$command,'/dev/null');
    my $select = IO::Select->new($out,$stderr);
    my $transcript = ''; my $started = 0; my $deadline = time()+20;
    my @steps=ref($keys) eq 'ARRAY' ? @$keys : ([0,$keys]);
    my ($last_step,$last_capture)=(0,0);
    while ($select->count && time() < $deadline) {
        for my $handle ($select->can_read(ref($keys) eq 'ARRAY' ? 0.01 : 0.1)) {
            my $n = sysread($handle,my $chunk,65536);
            if (!$n) { $select->remove($handle); next; }
            $transcript .= $chunk;
        }
        if (!$started && $transcript =~ /rendered \d+ effects/) { $started=1; $last_step=time(); }
        if ($started && @steps && time()-$last_step >= $steps[0][0]) {
            my (undef,$text,$check)=@{shift @steps};
            $check->(substr($transcript,$last_capture)) if $check;
            $last_capture=length($transcript);
            if (ref($text) eq 'CODE') { $text->($pid); }
            else { print {$in} $text; }
            $last_step=time();
        }
    }
    close $in;
    my $timed_out=$select->count;
    kill 'TERM',$pid if $timed_out;
    waitpid $pid,0;
    my $status=$?;
    ok(!$timed_out,"$name: completed before timeout");
    ok($started,"$name: rendered inside a pseudo-terminal");
    my $expected_status=($ENV{WRACK_TEST_EXIT} // 0)<<8;
    is($status,$expected_status,"$name: expected exit status");
    is(scalar @steps,0,"$name: all timed steps ran") if ref($keys) eq 'ARRAY';
    if ($ENV{WRACK_TEST_TTY_RESTORE}) {
        ok(-f "$dir/tty-before" && -f "$dir/tty-after","$name: captured terminal settings");
        if (-f "$dir/tty-before" && -f "$dir/tty-after") {
            is(read_file("$dir/tty-after"),read_file("$dir/tty-before"),"$name: restored terminal settings, including Ctrl-C");
        }
    }
    diag($transcript) if $timed_out || $status!=$expected_status;
    return $transcript;
}
my $keys = ":rate 1000\n:codec u8\n:goto 10ms\n:duration 20ms\ny1";
$keys .= ":select 100:120\ny2'1";
$keys .= "e/reverse\n\n\n";                        # Search, configure, apply reverse to buffer 1.
$keys .= ":apply \@2 xor mask=255\n";                # Directly target buffer 2 without changing selection.
$keys .= ":goto 200\nv10L\ny3:apply \@3 reverse\n"; # Visual selection and exact byte motion.
$keys .= ":select 300:310\ne/gain\n\n \x152\n\n"; # Parameter form: exact gain=2.
$keys .= "\ttu\x12uKJdu\n";                      # Chain bypass, undo/redo, reorder, delete/undo, target.
$keys .= ":select 500:510\nru";                    # Reverse, then undo that whole scoped action.
$keys .= ":duration nan\n:apply \@9 reverse\n";     # Errors must not alter existing output.
$keys .= ":save $recipe\n:write\n:q\n";
my $transcript = session('modal workbench',$keys,'-o',$output);
ok(-f $recipe,'saved recipe'); ok(-f $output,'wrote processed image');
if (-f $recipe && -f $output) {
    my $text=read_file($recipe);
    like($text,qr/^buffer 1 10:30$/m,'duration selection persisted in buffer 1');
    like($text,qr/^buffer 2 100:120$/m,'second buffer persisted');
    like($text,qr/^buffer 3 200:210$/m,'visual selection persisted');
    like($text,qr/^gain amount=2$/m,'parameter form value exported');
    my @effects = $text =~ /^(reverse|xor|gain)\b/gm;
    is(scalar @effects,4,'undo and reordering preserve four scoped effects');
    my $expected=$pixels;
    substr($expected,10,20)=reverse(substr($expected,10,20));
    substr($expected,100,20)=substr($expected,100,20) ^. ("\xff" x 20);
    substr($expected,200,10)=reverse(substr($expected,200,10));
    substr($expected,300,10)="\x00" x 10;
    ok(read_file($output) eq $header.$expected,'only the four chosen regions changed, with expected effects');
    my $null=gensym;
    my $pid=open3(my $ci,my $co,$null,$wrack,'-q','-r',$recipe,$input,'-o',$replay);
    close $ci; my $stdout=do { local $/; <$co> }; my $stderr=do { local $/; <$null> }; waitpid $pid,0;
    is($?,0,'CLI replays TUI recipe');
    is(read_file($replay),read_file($output),'CLI replay is byte-identical');
    my $out2="$dir/reopened.pgm"; my $recipe2="$dir/reopened.wrack";
    session('reopened buffers',":apply \@1 reverse\n:save $recipe2\n:write\n:q\n",'-r',$recipe,'-o',$out2);
    ok(-f $out2,'reopened session wrote output');
    if (-f $out2) {
        substr($expected,10,20)=substr($pixels,10,20);
        ok(read_file($out2) eq $header.$expected,'saved buffer works after reopening; applying reverse twice restores region');
    }
}
# At the minimum size, enter/leave visual mode, undo a buffer, and browse to the final effect.
my $third="$dir/cancel.wrack";
local $ENV{WRACK_TEST_ROWS}=24; local $ENV{WRACK_TEST_COLS}=80;
session('cancellation and empty buffers',":select 20:40\nv10L\e" . "y4u\x12:effects\nG\e" . ":save $third\n:q\n");
if (-f $third) { like(read_file($third),qr/^buffer 4 20:40$/m,'Esc restored prior selection; redo restored buffer'); }

# Decode the actual in-band Kitty frames. Undo/redo must restore identical
# pixels, not merely update the effect list or status message.
{
    local $ENV{WRACK_PREVIEW}='kitty';
    local $ENV{WRACK_PREVIEW_REFRESH}='immediate';
    my $t=session('live Kitty preview',":overlay off\n:select 10:30\nru\x12PP:overlay heat\nu:q!\n");
    my (@frames,$payload,$width,$height);
    while ($t =~ /\e_G([^;\e]+);([A-Za-z0-9+\/=]*)\e\\/g) {
        my ($control,$data)=($1,$2);
        if ($control =~ /a=T,/) {
            ($width)=$control =~ /(?:^|,)s=(\d+)/; ($height)=$control =~ /(?:^|,)v=(\d+)/;
            $payload='';
        }
        next unless defined $payload;
        $payload.=$data;
        if ($control =~ /(?:^|,)m=0(?:,|$)/) {
            my $rgb=decode_base64($payload);
            is(length($rgb),$width*$height*3,'Kitty frame is complete RGB data');
            my $hash=sha256_hex($rgb);
            push @frames,[$hash,$width,$height] unless @frames && $frames[-1][0] eq $hash;
            undef $payload;
        }
    }
    cmp_ok(scalar @frames,'>=',9,'image, edit, history, size and overlay changes produce new frames');
    if (@frames>=9) {
        isnt($frames[1][0],$frames[2][0],'applying reverse changes the displayed pixels');
        is($frames[3][0],$frames[1][0],'undo restores the original preview pixels');
        is($frames[4][0],$frames[2][0],'redo restores the processed preview pixels');
        cmp_ok($frames[5][1],'>',$frames[4][1],'P expands preview resolution');
        is($frames[6][0],$frames[4][0],'P returns to the same thumbnail');
        isnt($frames[7][0],$frames[6][0],'heat overlay annotates the processed region');
        is($frames[8][0],$frames[1][0],'undo removes both effect pixels and heat');
    }
    like($t,qr/\e_Ga=d,d=I,i=\d+,q=2\e\\/,'owned Kitty image is explicitly freed');
}
{
    local $ENV{WRACK_PREVIEW}='iterm';
    local $ENV{WRACK_PREVIEW_REFRESH}='immediate';
    my $t=session('inline PNG preview',":overlay off\nP\e:preview text\n:q\n");
    my @png=$t =~ /\e\]1337;File=inline=1;[^:]*:([A-Za-z0-9+\/=]+)\a/g;
    cmp_ok(scalar @png,'>=',3,'iTerm receives image frames in thumbnail and large views');
    for my $encoded (@png) {
        my $png=decode_base64($encoded);
        is(substr($png,0,8),"\x89PNG\r\n\x1a\n",'inline payload is a PNG');
        is(substr($png,-8,4),'IEND','inline PNG ends cleanly');
        my ($pos,$idat,$width,$height,$valid)=(8,'',0,0,1);
        while ($pos+12<=length($png)) {
            my ($n,$type)=unpack('Na4',substr($png,$pos,8));
            if ($pos+12+$n>length($png)) { $valid=0; last; }
            my $data=substr($png,$pos+8,$n);
            $valid &&= crc32($type.$data)==unpack('N',substr($png,$pos+8+$n,4));
            if ($type eq 'IHDR') { ($width,$height)=unpack('NN',$data); }
            $idat.=$data if $type eq 'IDAT';
            $pos+=12+$n;
        }
        ok($valid && $pos==length($png),'independent PNG CRC validation');
        my $raw=uncompress($idat);
        ok(defined($raw) && length($raw)==($width*3+1)*$height,'zlib decodes complete image scanlines');
    }
}

sub uploads ($t) { return scalar(() = $t =~ /\e_Ga=T,/g); }
sub removals ($t) { return scalar(() = $t =~ /\e_Ga=d,/g); }
sub retained ($label) { return sub ($t) { is(uploads($t),0,"$label: no upload"); is(removals($t),0,"$label: previous image retained"); }; }
sub updated ($label) { return sub ($t) { is(uploads($t),1,"$label: one latest frame"); }; }
{
    local $ENV{WRACK_PREVIEW}='kitty';
    local $ENV{WRACK_PREVIEW_REFRESH}; delete $ENV{WRACK_PREVIEW_REFRESH};
    session('deferred preview and refresh toggle',[
        [0.4,'v',updated('initial preview is immediate')],
        [0.05,'l',retained('visual mode starts without flashing')],
        [0.05,'l',retained('first movement stays deferred')],
        [0.05,'l',retained('continued movement restarts idle period')],
        [0.10,'',retained('no update before the idle delay')],
        [0.4,'l',updated('idle coalesces the entire movement burst')],
        [0.05,":preview immediate\n",retained('next movement is deferred')],
        [0.10,'l',updated('switching to immediate flushes the pending frame')],
        [0.10,'l',updated('immediate movement uploads without waiting')],
        [0.10,":preview deferred\n",updated('immediate refresh remains enabled')],
        [0.05,'l',retained('refresh preference itself does not retransmit')],
        [0.05,'l',retained('deferred preference restored')],
        [0.4,":overlay off\n",updated('restored debounce flushes after idle')],
        [0.4,'llll',updated('overlay change flushes after idle')],
        [0.4,'?',retained('moving with hidden overlays leaves image unchanged')],
        [0.4,'q',sub ($t) { is(uploads($t),0,'help cancels native preview'); is(removals($t),1,'help removes previous placement'); }],
        [0.4,":q!\n",updated('returning from help restores preview')],
    ]);
}

# :x saves both outputs, and does not leave the editor after a failed write.
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    session('save and exit defaults',":select 10:30\ny1r:overlay off\n:x\n");
    ok(-f "$cwd/input.wracked.pgm",':x writes default image path');
    ok(-f "$cwd/session.wrack",':x writes default recipe path');
    my $expected=$pixels; substr($expected,10,20)=reverse substr($expected,10,20);
    if (-f "$cwd/input.wracked.pgm") { is(read_file("$cwd/input.wracked.pgm"),$header.$expected,':x writes processed pixels with protected header'); }
    if (-f "$cwd/session.wrack") {
        like(read_file("$cwd/session.wrack"),qr/^buffer 1 10:30$/m,':x saves region buffers');
        like(read_file("$cwd/session.wrack"),qr/^reverse$/m,':x saves effect chain');
        unlike(read_file("$cwd/session.wrack"),qr/overlay/,':x does not serialize display settings');
    }
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    session('exit after manual saves',":save custom.wrack\n:write\n:x\n");
    ok(-f "$cwd/custom.wrack" && -f "$cwd/input.wracked.pgm",':x skips unchanged outputs saved earlier without needing force');
    ok(!-e "$cwd/session.wrack",':x retains the chosen recipe path');
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    session('save edits made after earlier saves',":save custom.wrack\n:write\nr:x!\n");
    is(read_file("$cwd/input.wracked.pgm"),$header.reverse($pixels),':x saves new pixels after an earlier write');
    like(read_file("$cwd/custom.wrack"),qr/^reverse$/m,':x saves new effects after an earlier recipe save');
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    session('failed output save remains open',":x missing/result.pgm\n:save custom.wrack\n:x result with spaces.pgm\n");
    ok(-f "$cwd/result with spaces.pgm" && -f "$cwd/custom.wrack",'after a failed :x, another destination can be saved and exited');
    ok(!-e "$cwd/session.wrack",'failed image write did not publish the recipe');
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD}; write_file("$cwd/input.wracked.pgm",'keep image');
    session('existing image is protected',"r:x\n:save still-open.wrack\n:q\n");
    is(read_file("$cwd/input.wracked.pgm"),'keep image',':x does not replace an existing image implicitly');
    ok(-f "$cwd/still-open.wrack",'image collision leaves editor open');
    ok(!-e "$cwd/session.wrack",'image collision does not publish a recipe');
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD}; write_file("$cwd/session.wrack",'keep recipe');
    session('recipe save failure can be retried',"r:x\n:save recovered.wrack\n:x\n");
    is(read_file("$cwd/session.wrack"),'keep recipe',':x does not replace an existing recipe implicitly');
    ok(-f "$cwd/recovered.wrack",'recipe collision leaves editor open for recovery');
    ok(-f "$cwd/input.wracked.pgm",'successful image write survives the recipe failure');
    if (-f "$cwd/input.wracked.pgm") { is(read_file("$cwd/input.wracked.pgm"),$header.reverse($pixels),'retry skips the image already saved by the first :x'); }
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    write_file("$cwd/session.wrack",'old recipe'); write_file("$cwd/input.wracked.pgm",'old image');
    session('forced save and exit',"r:x!\n");
    is(read_file("$cwd/input.wracked.pgm"),$header.reverse($pixels),':x! replaces the image');
    like(read_file("$cwd/session.wrack"),qr/^reverse$/m,':x! replaces the recipe');
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    session('image recipe path collision',":x!\n:save separate.wrack\n:xit\n",'-o','./session.wrack');
    ok(-f "$cwd/separate.wrack",'aliased destinations are rejected before save and exit');
    if (-f "$cwd/session.wrack") { is(read_file("$cwd/session.wrack"),$header.$pixels,'separate recipe path permits image save without corruption'); }
}

# The toggle restores the chosen heat/selection mode and changes only displayed
# RGB, not the rendered document or saved recipe.
{
    local $ENV{WRACK_PREVIEW}='kitty'; local $ENV{WRACK_PREVIEW_REFRESH}='immediate';
    my $t=session('preview overlay toggle',":overlay off\n:overlay on\n:overlay\n:overlay toggle\n:overlay heat\n:overlay off\n:overlay on\n:overlay selection\n:overlay\n:overlay\n:q\n",'-e','xor mask=1');
    my (@frames,$payload);
    while ($t =~ /\e_G([^;\e]+);([A-Za-z0-9+\/=]*)\e\\/g) {
        my ($control,$data)=($1,$2);
        $payload='' if $control =~ /a=T,/;
        next unless defined $payload;
        $payload.=$data;
        if ($control =~ /(?:^|,)m=0(?:,|$)/) { push @frames,sha256_hex(decode_base64($payload)); undef $payload; }
    }
    is(scalar @frames,11,'each explicit overlay change updates the native preview');
    if (@frames==11) {
        isnt($frames[0],$frames[1],'off removes the coloured annotations');
        is($frames[2],$frames[0],'on restores both annotations');
        is($frames[3],$frames[1],'bare overlay toggles off');
        is($frames[4],$frames[0],'overlay toggle restores annotations');
        is($frames[7],$frames[5],'on restores heat-only mode');
        is($frames[10],$frames[8],'bare toggle restores selection-only mode');
    }
}
# O shares command-mode overlay settings without adding an edit.
{
    local $ENV{WRACK_PREVIEW}='kitty'; local $ENV{WRACK_PREVIEW_REFRESH}='immediate';
    my ($path,$image)=map { "$dir/overlay-key.$_" } qw(wrack pgm);
    my $t=session('O toggles overlays across workbench modes',":overlay heat\nOOPOOvOO\ep\tOO\tOO\t:w $image\n:s $path\n:q\n",'-e','xor mask=1');
    my (@frames,$payload);
    while ($t =~ /\e_G([^;\e]+);([A-Za-z0-9+\/=]*)\e\\/g) {
        my ($control,$data)=($1,$2);
        $payload='' if $control =~ /a=T,/;
        next unless defined $payload;
        $payload.=$data;
        if ($control =~ /(?:^|,)m=0(?:,|$)/) { push @frames,sha256_hex(decode_base64($payload)); undef $payload; }
    }
    is(scalar @frames,14,'O updates overlays in Normal, Visual, Chain and Buffers');
    if (@frames==14) {
        isnt($frames[1],$frames[2],'O removes heat in the small preview');
        is($frames[1],$frames[3],'O restores the heat-only style in the small preview');
        isnt($frames[4],$frames[5],'O removes heat in the large preview');
        is($frames[4],$frames[6],'O restores heat in the large preview');
        is($frames[7],$frames[5],'Visual O removes heat in the large preview');
        is($frames[8],$frames[6],'Visual O restores the chosen heat-only style');
        is($frames[10],$frames[2],'Chain O removes heat');
        is($frames[11],$frames[9],'Chain O restores heat without leaving the panel');
        is($frames[12],$frames[10],'Buffers O removes heat');
        is($frames[13],$frames[9],'Buffers O restores heat without leaving the panel');
    }
    $t =~ s/\e\[[0-?]*[ -\/]*[\@-~]//g;
    like($t,qr/O toggle \|/,'large preview advertises the overlay shortcut');
    like($t,qr/O overlay/,'quick help advertises the overlay key');
    ok(-f $image && -f $path,'overlay key session saves image and recipe');
    if (-f $image && -f $path) {
        is(read_file($image),$header.($pixels ^. ("\x01" x length($pixels))),'overlay key does not alter rendered bytes');
        unlike(read_file($path),qr/overlay/,'overlay key is not serialized in recipes');
    }
}
{
    local $ENV{WRACK_PREVIEW}='kitty'; local $ENV{WRACK_PREVIEW_REFRESH}='deferred';
    my ($path,$undone)=map { "$dir/overlay-visual-$_.wrack" } qw(selected undone);
    my @steps=([0.4,"o:select 20:40\nv20L"]);
    # Check decoded pixels after the normal idle delay, including original view
    # with no effects, as in the reported failure. Toggles must retain Visual.
    for my $size (qw(small large)) {
        my ($annotated,$clean);
        my $frame=sub ($t) {
            my ($payload,@frames);
            while ($t =~ /\e_G([^;\e]+);([A-Za-z0-9+\/=]*)\e\\/g) {
                my ($control,$data)=($1,$2);
                $payload='' if $control =~ /a=T,/;
                next unless defined $payload;
                $payload.=$data;
                if ($control =~ /(?:^|,)m=0(?:,|$)/) { push @frames,sha256_hex(decode_base64($payload)); undef $payload; }
            }
            is(scalar @frames,1,"$size Visual preview refreshes once after idle");
            return $frames[0];
        };
        push @steps,
            [0.4,'O',sub ($t) { $annotated=$frame->($t); }],
            [0.4,'O',sub ($t) { $clean=$frame->($t); isnt($clean,$annotated,"$size Visual toggle removes annotations"); }],
            [0.4,'O',sub ($t) { is($frame->($t),$annotated,"$size Visual toggle restores annotations"); }],
            [0.4,'O',sub ($t) { is($frame->($t),$clean,"$size Visual toggle still removes annotations after repeated use"); }],
            [0.4,$size eq 'small' ? 'p' : "L\ny1",sub ($t) { is($frame->($t),$annotated,"$size Visual toggle still restores annotations after repeated use"); }];
    }
    push @steps,[0.4,":s $path\nu:s $undone\nu:q\n"];
    my $t=session('repeated Visual overlay toggles with deferred preview',\@steps);
    like($t,qr/nothing to undo/,'overlay toggles create no undo entries');
    ok(-f $path && -f $undone,'Visual toggle session saved selection and undone state');
    if (-f $path && -f $undone) {
        like(read_file($path),qr/^buffer 1 20:41$/m,'toggling overlays preserves Visual mode, anchor and cursor');
        unlike(read_file($undone),qr/^buffer /m,'one undo removes the stored buffer after all toggles');
    }
}
{
    my ($path,$image)=map { "$dir/progress.$_" } qw(wrack pgm);
    my $t=session('effect form paints processing before rendering',":effects reverb\n\n\nu\x12:render\n:s $path\n:w $image\n:q\n");
    $t =~ s/\e\[[0-?]*[ -\/]*[\@-~]//g;
    my $notice=index($t,'Processing effect chain; this may take a while');
    my $effect=index($t,'Processing 1/1 reverb');
    my $finished=index($t,'rendered 1 effects',$effect);
    ok($notice>=0,'processing notice is flushed even with queued keys');
    ok($effect>$notice,'named per-effect progress follows the initial notice');
    ok($finished>$effect,'completion follows the processing indicator');
    like($t,qr/100%/,'completed effect reaches 100 percent');
    ok(-f $path && -f $image,'render progress does not prevent save and exit');
    if (-f $path && -f $image) {
        like(read_file($path),qr/^reverb /m,'undo and redo still restore the applied effect');
        is(length(read_file($image)),length($header.$pixels),'progress does not change image length');
    }
    # Use the high default shelf frequency to exercise rollback.
    $t=session('filter failure after processing notice',":rate 1000\n:effects shelf\n\n\n\e\e:q!\n");
    $t =~ s/\e\[[0-?]*[ -\/]*[\@-~]//g;
    like($t,qr/Processing effect chain/,'failed render also starts with a processing notice');
    like($t,qr/frequency must be below Nyquist/,'render failure replaces the indicator with its error');
}
# The help reference uses separate, independently scrollable command columns.
# Exercise the real modal loop at the minimum size, including entries below
# the first screen and returning to an edit with its undo history intact.
sub help_has ($label,@text) {
    return sub ($t) {
        $t =~ s/\e\[[0-?]*[ -\/]*[\@-~]//g;
        like($t,qr/\Q$_\E/,"$label: $_") for @text;
    };
}
{
    my $help_recipe="$dir/help.wrack"; my $help_image="$dir/help.pgm";
    session('complete help at 80x24',[
        [0,":select 20:40\nr?"],
        [0.1,'G',help_has('key columns','Motion / selection','Edits / view','Focus / prompts')],
        [0.1,"\tG",help_has('motion column end','REGION UNITS')],
        [0.1,'2',help_has('edit column end','GUARDS')],
        [0.1,'3',help_has('mode columns','Chain','Buffers','Effects / parameters','Toggle bypass.')],
        [0.1,"\tG",help_has('command columns','Regions / settings','Effects / preview','Files / session',':apply @N EFFECT PARAMS')],
        # Curses may reuse a leading colon already present on the screen.
        [0.1,'4',help_has('file commands at end','q! / :quit!','Open this reference.')],
        [0.1,"\tgG",help_has('effect and recipe columns','Sample effects','Byte effects','Recipe directives','gain','reverse')],
        [0.1,"\tG",help_has('last sample effect','flanger','feedback=0.6')],
        [0.1,'5',help_has('last byte effect','shift','2147483647')],
        [0.1,"\tG",help_has('shell reference','Commands / discovery','Effect options','Files / safety')],
        [0.1,"qu:save $help_recipe\n:write $help_image\n:q\n",help_has('shell column end','WRACK_PREVIEW_REFRESH=')],
    ]);
    if (-f $help_recipe) { unlike(read_file($help_recipe),qr/^reverse$/m,'help navigation added no undo steps'); }
    ok(-f $help_image,'help returns to an editable workbench');
    if (-f $help_image) { is(read_file($help_image),$header.$pixels,'undo after help restores the original pixels'); }
}
{
    local $ENV{WRACK_TEST_ROWS}=38; local $ENV{WRACK_TEST_COLS}=120;
    my $help_recipe="$dir/help-visual.wrack";
    session('help preserves Visual mode',":select 20:40\nv12L:help\n2l\tG\e[Zg\e[6~\e[5~h?\ny4:save $help_recipe\n:q\n");
    if (-f $help_recipe) { like(read_file($help_recipe),qr/^buffer 4 20:32$/m,'help navigation leaves the Visual selection intact'); }
}
# Start a real PTY with normal Ctrl-C signal handling. The TUI must take control
# of the key and preserve edits; external signals are exercised separately.
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    local $ENV{WRACK_TEST_TTY_RESTORE}=1;
    my $cwd=$ENV{WRACK_TEST_CWD};
    session('Ctrl-C preserves unsaved work and hint expires',[
        [0,'r'],
        [0.1,"\x03"],
        [0.2,'',help_has('Ctrl-C quit hint','Ctrl-C cancels; use :q to quit')],
        [3.2,":x\n",help_has('hint expires without another key','NORMAL')],
    ]);
    ok(-f "$cwd/input.wracked.pgm" && -f "$cwd/session.wrack",'after Ctrl-C, :x writes both image and recipe');
    if (-f "$cwd/input.wracked.pgm") { is(read_file("$cwd/input.wracked.pgm"),$header.reverse($pixels),'Ctrl-C preserved the processed pixels'); }
    if (-f "$cwd/session.wrack") { like(read_file("$cwd/session.wrack"),qr/^reverse$/m,'Ctrl-C preserved the unsaved effect'); }
}
{
    my $path="$dir/ctrl-c-regions.wrack";
    session('Ctrl-C selection, help and prefix cancellation',[
        [0,":select 20:40\nv12L"], [0.1,"\x03"],
        [0.1,"y1:select 100:120\nv10L?"], [0.1,"\x03"],
        [0.1,"\ny2y"], [0.1,"\x03"],
        [0.1,"y3'"], [0.1,"\x03"],
        [0.1,":goto 200\n100"], [0.1,"\x03"],
        [0.1,"LvL\ny4:save $path\n:q\n"],
    ]);
    ok(-f $path,'cancellation leaves region editing usable');
    if (-f $path) {
        my $text=read_file($path);
        like($text,qr/^buffer 1 20:40$/m,'Ctrl-C restores the pre-Visual selection');
        like($text,qr/^buffer 2 100:110$/m,'Ctrl-C closes help and preserves its underlying Visual mode');
        like($text,qr/^buffer 3 100:110$/m,'Ctrl-C cancels a pending register store');
        like($text,qr/^buffer 4 201:202$/m,'Ctrl-C cancels a pending recall and motion count');
    }
}
{
    my $path="$dir/ctrl-c-forms.wrack";
    my $cancel_image="$dir/cancelled.pgm"; my $cancel_recipe="$dir/cancelled.wrack";
    session('Ctrl-C forms, prompts, panels and preview',[
        [0,":gain amount=2\ne/gain\n\n"], [0.1,"\x03"], [0.1,"\x03"],
        [0.1,":effects gain\n\ni\x153"], [0.1,"\x03"],
        [0.1,"\n:effects echo\n/reverse"], [0.1,"\x03"],
        [0.1,"\n"],
        [0.1,"\x03",help_has('cancelled filter restores original effect','APPLY echo')], [0.1,"\x03"],
        [0.1,"\tel"], [0.1,"\x03"], [0.1,"\x03"],
        [0.1,":buffers\n"], [0.1,"\x03"],
        [0.1,'P'], [0.1,"\x03"],
        [0.1,'aecho delay=10',help_has('large preview cancelled','REGISTERS')], [0.1,"\x03"],
        [0.1,'D123'], [0.1,"\x03"],
        [0.1,":w $cancel_image"], [0.1,"\x03"],
        [0.1,":s $cancel_recipe"], [0.1,"\x03"],
        [0.1,':q!'], [0.1,"\x03"],
        [0.1,"u\x12:save $path\n:q\n"],
    ]);
    ok(!-e $cancel_image && !-e $cancel_recipe,'Ctrl-C cancels write/save commands without writing');
    ok(-f $path,'Ctrl-C cancels :q! without quitting');
    if (-f $path) {
        my @effects=read_file($path) =~ /^(gain.*|echo.*)$/mg;
        is_deeply(\@effects,['gain amount=2','gain amount=1.5'],'cancelled forms preserve applied effects, exact-value defaults and undo history');
    }
}
{
    my $image="$dir/burst-cancelled.pgm"; my $path="$dir/burst-cancel.wrack";
    session('Ctrl-C stays ordered in a burst of keys',"r:write $image\x03\n:save $path\n:q\n");
    ok(!-e $image,'Ctrl-C cancels the partially typed write before Enter can execute it');
    ok(-f $path,'keys after Ctrl-C remain usable');
    if (-f $path) { like(read_file($path),qr/^reverse$/m,'rapid Ctrl-C preserves the earlier edit'); }
}
{
    local $ENV{WRACK_TEST_ISIG}=0;
    my $path="$dir/ctrl-c-byte.wrack";
    session('literal Ctrl-C is also cancellation',[
        [0,'r:q!'], [0.1,"\x03"], [0.1,":save $path\n:q\n"],
    ]);
    ok(-f $path,'literal Ctrl-C cancels the command without exiting');
}

# script's single child execs wrack. Send signals to that owned process only.
sub signal_tui ($signal) {
    return sub ($pid) {
        my @children=read_file("/proc/$pid/task/$pid/children") =~ /(\d+)/g;
        is(scalar @children,1,"$signal: found the TUI child");
        is(kill($signal,$children[0]),1,"$signal: delivered to TUI") if @children==1;
    };
}
{
    my $path="$dir/ctrl-c-signal.wrack";
    session('external SIGINT also cancels',[
        [0,'r:q!'], [0.1,signal_tui('INT')], [0.1,":save $path\n:q\n"],
    ]);
    ok(-f $path,'external SIGINT cancels the prompt without losing work');
}
{
    my $path="$dir/colon-quit.wrack"; my $image="$dir/colon-quit.pgm";
    session('quitting requires the command prompt',"q:select 20:40\nv10Lq\ny1r:q\n:save $path\nq:write $image\n:q\n");
    ok(-f $path,'plain q leaves Normal and Visual open, and :q protects unsaved edits');
    ok(-f $image,'plain q also leaves a saved session open');
    if (-f $path) {
        like(read_file($path),qr/^buffer 1 20:30$/m,'plain q preserves the Visual selection');
        like(read_file($path),qr/^reverse$/m,'refused :q preserves the effect chain');
    }
    if (-f $image) {
        my $expected=$pixels; substr($expected,20,10)=reverse substr($expected,20,10);
        is(read_file($image),$header.$expected,'image can be written before an explicit :q exits');
    }
}
{
    local $ENV{WRACK_TEST_CWD}=tempdir(DIR=>$dir,CLEANUP=>1);
    my $cwd=$ENV{WRACK_TEST_CWD};
    write_file("$cwd/locked.pgm",'keep image'); write_file("$cwd/locked.wrack",'keep recipe');
    session('writing and saving require commands',[
        [0,"ws:select 20:40\nv10Lws\ny1r"],
        [0.1,":w\n:s\n:write long.pgm\n:save long.wrack\n:w short.pgm\n:s short.wrack\n:s\t completed.wrack\n:w locked.pgm\n:s locked.wrack\n",sub ($t) {
            ok(!-e "$cwd/input.wracked.pgm" && !-e "$cwd/session.wrack",'plain w/s in Normal and Visual do not write files');
        }],
        [0.1,":w! locked.pgm\n:s! locked.wrack\n:q\n",sub ($t) {
            is(read_file("$cwd/locked.pgm"),'keep image',':w protects existing images');
            is(read_file("$cwd/locked.wrack"),'keep recipe',':s protects existing recipes');
        }],
    ]);
    my $expected=$pixels; substr($expected,20,10)=reverse substr($expected,20,10);
    for my $file (qw(input.wracked.pgm long.pgm short.pgm locked.pgm)) {
        ok(-f "$cwd/$file","write command created $file");
        if (-f "$cwd/$file") { is(read_file("$cwd/$file"),$header.$expected,"$file contains the selected effect"); }
    }
    for my $file (qw(session.wrack long.wrack short.wrack completed.wrack locked.wrack)) {
        ok(-f "$cwd/$file","save command created $file");
        if (-f "$cwd/$file") {
            like(read_file("$cwd/$file"),qr/^buffer 1 20:30$/m,"$file preserves selection buffer");
            like(read_file("$cwd/$file"),qr/^reverse$/m,"$file preserves the effect chain");
        }
    }
}
{
    my $path="$dir/start-motion.wrack";
    session('caret jumps to data start',":goto 100\n0vL\ny1:goto 200\n^v10L\ny2:goto 50\nv^\ny3:goto 200\nv100L\ny4:s $path\n:q\n");
    ok(-f $path,'navigation session saved');
    if (-f $path) {
        my $text=read_file($path);
        like($text,qr/^buffer 1 100:101$/m,'0 alone leaves the cursor in place');
        like($text,qr/^buffer 2 0:10$/m,'^ jumps to the protected data start in Normal mode');
        like($text,qr/^buffer 3 0:50$/m,'^ extends a Visual selection back to data start');
        like($text,qr/^buffer 4 200:300$/m,'zeros remain valid in motion counts');
    }
}
{
    my @effects=qw(reverb delay amplify compressor pitch notch shelf chorus flanger);
    my ($path,$image,$rerun)=map { "$dir/dsp.$_" } qw(wrack pgm replay.pgm);
    my $commands=":select 200:3800\n:effects reverb\n\nkl\n"; # Edit the ninth parameter, wetonly.
    $commands.=join('',map { ":effects $_\n\n\n" } @effects[1..$#effects]);
    $commands.="u\x12:s $path\n:w $image\n:q\n";
    my $t=session('new effect forms at 80x24',$commands);
    ok(-f $path && -f $image,'new effect session saved image and recipe');
    if (-f $path && -f $image) {
        my $text=read_file($path);
        like($text,qr/^reverb .* wetonly=1$/m,'ninth reverb parameter is reachable and exported');
        for my $effect (@effects) { like($text,qr/^\Q$effect\E(?: |$)/m,"$effect selected by exact name in browser"); }
        is(substr(read_file($image),0,length($header)+200),$header.substr($pixels,0,200),'DSP forms preserve header and unselected prefix');
        is(substr(read_file($image),length($header)+3800),substr($pixels,3800),'DSP forms preserve unselected suffix');
        my $null=gensym; my $pid=open3(my $ci,my $co,$null,$wrack,'-q','-r',$path,$input,'-o',$rerun);
        close $ci; my $stdout=do { local $/; <$co> }; my $stderr=do { local $/; <$null> }; waitpid $pid,0;
        is($?,0,'CLI replays all new effect forms');
        is(read_file($rerun),read_file($image),'TUI and CLI new DSP results match after undo/redo');
    }
    my @steps=([0,'?4']);
    push @steps,[0.03,"\e[6~"] for 1..80;
    push @steps,[0.1,"q:q\n"];
    $t=session('all new DSP help is scrollable',\@steps);
    $t =~ s/\e\[[0-?]*[ -\/]*[\@-~]//g;
    like($t,qr/\Q$_\E/,"? Effects includes $_") for @effects;
    like($t,qr/wetonly=0/, '? help includes the ninth reverb control');
}
# Repeats are cumulative actions with captured targets, independent undo steps,
# and recipe entries. Keep an earlier effect to catch accidental chain repeats.
{
    my $commands=":select 100:110\n:xor mask=1\n:select 20:40\n:effects bias\n\ni\x150.125\n\n";
    $commands.=":select 300:310\n:repeat\n:repeat\n:rep\t\n";
    for my $passes (reverse 0..4) {
        $commands.="u" if $passes<4;
        $commands.=":w $dir/repeat-$passes.pgm\n:s $dir/repeat-$passes.wrack\n";
    }
    $commands.="\x12" x 4;
    $commands.=":w $dir/repeat-redo.pgm\n:s $dir/repeat-redo.wrack\n";
    # Branch from an undo: repeating replaces the redo path with a fresh edit.
    $commands.="u:repeat\n\x12:render\nu:w $dir/repeat-branch.pgm\n:s $dir/repeat-branch.wrack\n:q\n";
    my $t=session('repeat cumulative effects with undo and redo',$commands,'--codec','u8');
    like($t,qr/nothing to redo/,'repeating after undo clears redo history');
    for my $state (0..4,'redo','branch') {
        my $passes=$state eq 'redo' ? 4 : $state eq 'branch' ? 3 : $state;
        my ($image,$path)=map { "$dir/repeat-$state.$_" } qw(pgm wrack);
        ok(-f $image && -f $path,"repeat $state: saved image and recipe");
        next unless -f $image && -f $path;
        my $expected=$pixels;
        substr($expected,20,20)=join('',map { chr($_+16*$passes) } 20..39);
        substr($expected,100,10)=substr($pixels,100,10) ^. ("\x01" x 10);
        is(read_file($image),$header.$expected,"repeat $state: $passes passes on original target, earlier effect once");
        my $text=read_file($path);
        my @bias=$text =~ /^bias amount=0\.125$/gm;
        my @xor=$text =~ /^xor mask=1$/gm;
        is(scalar @bias,$passes,"repeat $state: each pass is its own recipe action");
        is(scalar @xor,1,"repeat $state: earlier action remains intact");
    }
    if (-f "$dir/repeat-redo.wrack" && -f "$dir/repeat-redo.pgm") {
        my $null=gensym;
        my $pid=open3(my $ci,my $co,$null,$wrack,'-q','-r',"$dir/repeat-redo.wrack",$input,'-o',"$dir/repeat-replay.pgm");
        close $ci; my $stdout=do { local $/; <$co> }; my $stderr=do { local $/; <$null> }; waitpid $pid,0;
        is($?,0,'CLI replays repeated effects');
        is(read_file("$dir/repeat-replay.pgm"),read_file("$dir/repeat-redo.pgm"),'repeated effects replay byte-identically after redo');
    }
}
{
    my $t=session('repeat without effects leaves session clean',":repeat\nu:q\n");
    like($t,qr/no enabled effect to repeat/,'empty chain explains why repeat cannot run');
    like($t,qr/nothing to undo/,'failed repeat adds no undo step');
    my ($path,$image)=map { "$dir/repeat-bypass.$_" } qw(wrack pgm);
    $t=session('repeat skips bypassed effects',":select 20:40\n:bias amount=0.125\n:off reverse\n:repeat\n:s $path\n:w $image\n:q\n",'--codec','u8');
    $t=session('entirely bypassed repeat leaves session clean',":repeat\nu:q\n",'-e','off reverse');
    like($t,qr/no enabled effect to repeat/,'entirely bypassed chain has nothing to repeat');
    like($t,qr/nothing to undo/,'bypassed repeat adds no history');
    ok(-f $path && -f $image,'repeat with bypassed tail saved image and recipe');
    if (-f $path && -f $image) {
        my $expected=$pixels; substr($expected,20,20)=join('',map { chr($_+32) } 20..39);
        is(read_file($image),$header.$expected,'repeat finds last enabled action before bypassed tail');
        my @bias=read_file($path) =~ /^bias amount=0\.125$/gm;
        is(scalar @bias,2,'bypassed tail is not copied by repeat');
    }
}
{
    local $ENV{WRACK_PREVIEW}='kitty'; local $ENV{WRACK_PREVIEW_REFRESH}='immediate';
    my ($path,$image)=map { "$dir/preview-keys.$_" } qw(wrack pgm);
    my $t=session('p and P only toggle preview',"pP\tpP\t\tpP:s $path\n:w $image\nu:q\n",'-e','xor mask=1');
    my @widths=$t =~ /\e_Ga=T,[^;\e]*?s=(\d+)/g;
    cmp_ok(scalar @widths,'>=',7,'both preview keys repaint from Normal, Chain and Buffers');
    if (@widths>=7) {
        for my $i (1,3,5) {
            cmp_ok($widths[$i],'>',$widths[$i-1],'p expands the native preview');
            is($widths[$i+1],$widths[$i-1],'P shrinks back to the original size');
        }
    }
    like($t,qr/nothing to undo/,'preview toggles do not add undo steps');
    like($t,qr{p/P preview},'quick help advertises both preview keys');
    like($t,qr{p/P/Esc close},'large preview advertises both keys');
    ok(-f $path && -f $image,'preview key session saved image and recipe');
    if (-f $path && -f $image) {
        my @xor=read_file($path) =~ /^xor mask=1$/gm;
        is(scalar @xor,1,'preview keys do not add recipe actions');
        is(read_file($image),$header.($pixels ^. ("\x01" x length($pixels))),'preview keys leave rendered bytes intact');
    }
}
for my $signal (qw(TERM HUP)) {
    local $ENV{WRACK_TEST_EXIT}=130;
    session("$signal still terminates cleanly",[[0,'r'],[0.1,signal_tui($signal)]]);
}
{
    my ($path,$image)=map { "$dir/startup-save.$_" } qw(wrack pgm);
    session('startup recipe destination',"r:x\n",'--save-recipe',$path,'-o',$image);
    ok(-f $path && -f $image,'--save-recipe sets the destination used by :x');
    if (-f $path) { like(read_file($path),qr/^reverse$/m,'startup recipe destination contains later edits'); }
    my $t=session('TUI recipe cannot overwrite the input',":s! $input\n:q\n");
    like($t,qr/recipe must differ/,'TUI rejects recipe/input collision even with force');
    is(read_file($input),$header.$pixels,'TUI recipe collision preserves the input');
}
{
    my ($source,$path,$image,$replay)=map { "$dir/parity.$_" } qw(source.wrack wrack pgm replay.pgm);
    write_file($source,"codec u8\nrate 1000\nbuffer 1 20ms:40smpl\nuse 1\nbias amount=0.125\ncodec alaw\nrange 200:300\nrepeat 3\n");
    session('TUI imports timed ranges and repeats',":s $path\n:w $image\n:q\n",'-r',$source);
    ok(-f $path && -f $image,'TUI exports the timed repeated recipe');
    if (-f $path && -f $image) {
        my @effects=read_file($path) =~ /^bias /gm; is(scalar @effects,4,'repeated recipe actions become independently editable TUI entries');
        my $null=gensym; my $pid=open3(my $ci,my $co,$null,$wrack,'-q','-r',$source,$input,'-o',$replay);
        close $ci; my $stdout=do { local $/; <$co> }; my $stderr=do { local $/; <$null> }; waitpid $pid,0;
        is($?,0,'CLI executes original timed recipe'); is(read_file($replay),read_file($image),'TUI and CLI agree on captured time units and repeats');
    }
}
SKIP: {
    # The TUI must not change decimal syntax when enabling Unicode for curses.
    my $locale=qx(locale -a 2>/dev/null);
    skip 'a decimal-comma locale is unavailable',5 unless $locale =~ /^de_DE\.utf8$/m;
    local $ENV{LC_ALL}='de_DE.utf8';
    my $path="$dir/locale.wrack";
    session('locale-independent recipe numbers',":bias amount=0.125\n:s $path\n:q\n");
    ok(-f $path,'saved recipe in decimal-comma locale');
    if (-f $path) { like(read_file($path),qr/^bias amount=0\.125$/m,'recipes keep portable decimal points'); }
}
done_testing;
