#!/usr/bin/env perl
use v5.36;
use Fcntl qw(O_WRONLY O_CREAT O_EXCL);

# A procedural 24-bit test card: gradients, hard edges, fine texture, circles.
# Deliberately no graphics libraries or downloaded assets.
my $path = shift // 'demo.bmp';
die "usage: $0 [new-output.bmp]\n" if @ARGV;
my ($width, $height) = (512, 384);
my $stride = ($width * 3 + 3) & ~3;
my $pixels = '';
for my $row (0..$height-1) {
    my $y = $height - 1 - $row;
    my $line = '';
    for my $x (0..$width-1) {
        my ($dx, $dy) = ($x-$width/2, $y-$height/2);
        my $radius = sqrt($dx*$dx + $dy*$dy);
        my $stripe = int($x/32) % 2;
        my $r = int(255*$x/($width-1));
        my $g = int(255*$y/($height-1));
        my $b = int(127+110*sin($x/19 + $y/27));
        if ($radius < 112) {
            my $ring = int($radius/12) % 2;
            ($r,$g,$b) = $ring ? (232,214,162) : (24,41,53);
        }
        if ($y > 300) { ($r,$g,$b) = ($stripe ? 230 : 32, int(100+80*sin($x/11)), $stripe ? 60 : 210); }
        if ($y < 32) { ($r,$g,$b) = (($x ^ $y) & 255, ($x*3) & 255, ($y*8) & 255); }
        $line .= pack('CCC',$b,$g,$r);
    }
    $pixels .= $line . ("\0" x ($stride-length($line)));
}
my $header = 'BM' . pack('VvvV',54+length($pixels),0,0,54)
    . pack('VVVvvVVVVVV',40,$width,$height,1,24,0,length($pixels),2835,2835,0,0);
sysopen my $f,$path,O_WRONLY|O_CREAT|O_EXCL,0644 or die "$path: $!\n";
binmode $f;
print {$f} $header,$pixels or die "$path: $!\n";
close $f or die "$path: $!\n";
say "$path: ${width}x${height}, ",length($pixels)," pixel bytes";
