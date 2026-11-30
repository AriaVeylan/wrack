use v5.36;
use Test::More;
use Cwd qw(abs_path);
use IPC::Open3;
use IO::Select;
use Symbol qw(gensym);
use Time::HiRes qw(time);
use File::Temp qw(tempdir);

plan skip_all=>'built without ncurses' if defined($ENV{WRACK_TUI}) && !$ENV{WRACK_TUI};
my ($script)=grep { -x $_ } map { "$_/script" } split /:/,$ENV{PATH};
plan skip_all=>'Linux util-linux script is required' unless $script && $^O eq 'linux';
my $wrack=$ENV{WRACK} // abs_path('build/wrack');
sub quote ($s) { $s =~ s/'/'\\''/g; return "'$s'"; }
my $dir=tempdir(CLEANUP=>1);
for my $args (['--help'],['-h'],['help'],['tui','--help']) {
    local $ENV{TERM}='xterm-256color';
    my $launch=join(' ',map { quote($_) } ($wrack,@$args));
    my $command='cd '.quote($dir)." && stty rows 24 cols 100 isig intr '^C' && stty -g > before && $launch; help_status=\$?; stty -g > after; exit \"\$help_status\"";
    my $err=gensym; my $pid=open3(my $in,my $out,$err,$script,'-q','-e','-c',$command,'/dev/null');
    my $select=IO::Select->new($out,$err); my $text=''; my $sent=0; my $deadline=time()+10;
    while ($select->count && time()<$deadline) {
        for my $fh ($select->can_read(0.1)) {
            my $n=sysread($fh,my $chunk,65536);
            if (!$n) { $select->remove($fh); next; }
            $text.=$chunk;
        }
        if (!$sent && $text =~ /WRACK HELP/) { print {$in} "1\tG3\tG4\tG5\x03"; $sent=1; }
    }
    close $in; my $timeout=$select->count; kill 'TERM',$pid if $timeout; waitpid $pid,0;
    ok(!$timeout,"@$args closes with Ctrl-C"); is($?,0,"@$args exits successfully");
    like($text,qr/WRACK HELP/,"@$args opens the interactive reference without an input");
    like($text,qr/Commands \/ discovery/,"@$args starts on Shell");
    open my $before,'<',"$dir/before" or die $!; open my $after,'<',"$dir/after" or die $!;
    is(do { local $/; <$after> },do { local $/; <$before> },"@$args restores terminal settings");
}
done_testing;
