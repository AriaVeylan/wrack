use v5.36;
use Test::More;
use Cwd qw(abs_path);

sub read_file ($path) { open my $f,'<',$path or die $!; local $/; return <$f>; }
my $wrack=$ENV{WRACK} // abs_path('build/wrack');
open my $pipe,'-|',$wrack,'--help-text' or die $!;
my $usage=do { local $/; <$pipe> }; close $pipe;
is($?,0,'text help exits successfully');
my $main=read_file('src/main.c');
my $help=read_file('src/tui_help.h');
my $man=read_file('docs/wrack.1'); $man =~ s/\\-/-/g;
my ($version)=read_file('include/wrack.h') =~ /^#define WR_VERSION "([^"]+)"$/m;
ok(defined($version),'found release version');
like($usage,qr/^wrack \Q$version\E --/,'text help shows full release version');
like($man,qr/"wrack \Q$version\E"/,'manual version matches the executable');
like(read_file('CHANGELOG.md'),qr/^## \Q$version\E — \d{4}-\d{2}-\d{2}$/m,'current release has a dated changelog entry');
like(read_file('docs/release-notes.md'),qr/^# wrack \Q$version\E$/m,'GitHub release notes match the current version');
my ($options)=$main =~ /static const struct option options\[\] = \{(.*?)\n    \};/s;
ok(defined($options),'found authoritative CLI option table');
for my $option ($options =~ /\{"([a-z-]+)"/g) {
    like($usage,qr/--\Q$option\E\b/,"--$option in text help");
    like($help,qr/--\Q$option\E\b/,"--$option in interactive help");
    like($man,qr/--\Q$option\E\b/,"--$option in man page");
}
my @manifest=grep { length && !/^#/ } split /\n/,read_file('MANIFEST');
my %paths=map { $_=>1 } @manifest;
is(scalar(keys %paths),scalar(@manifest),'source manifest has no duplicates');
ok(-f $_,"manifest file exists: $_") for @manifest;
for my $path (glob('src/*'),glob('include/*'),glob('tests/*'),glob('tools/*'),glob('recipes/*'),glob('docs/*'),glob('examples/*')) {
    next unless -f $path && $path =~ /\.(?:c|h|t|pl|wrack|md|1)$/;
    ok($paths{$path},"public source included: $path");
}
ok(!grep(m{^(?:personal|build|dist|\.git|\.aws|\.agents|\.codex)/},@manifest),'private and generated trees excluded from source manifest');
done_testing;
