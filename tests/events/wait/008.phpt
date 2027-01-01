--TEST--
A blocker can poll another channel before resuming the outer poll
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\Channel;
use parallel\Events;

$input = new Channel(1);
$input->send('message');
$inner = new Events();
$inner->addChannel($input);

$output = new Channel(1);
$outer = new Events();
$outer->addChannel($output);
$outer->setBlocker(function () use ($inner, $output) {
    $output->send($inner->poll()->value);
    return false;
});

var_dump($outer->poll()->value);
var_dump(count($inner), count($outer));
?>
--EXPECT--
string(7) "message"
int(0)
int(0)
