--TEST--
Check objects with declared and dynamic properties as task argument and return value (GH-420)
--SKIPIF--
<?php
if (!extension_loaded('parallel')) {
    echo 'skip';
}
?>
--FILE--
<?php
use parallel\Runtime;

$bootstrap = __DIR__ . '/../channel/028.inc';

require $bootstrap;

$runtime = new Runtime($bootstrap);

$argument = new ChannelDynamicMessage();
$argument->dynamic = 'argument';

$future = $runtime->run(static function (ChannelDynamicMessage $argument): ChannelDynamicMessage {
    $argument->declared = 'changed';
    $argument->dynamic = implode(',', get_object_vars($argument));

    return $argument;
}, [$argument]);

$runtime->close();
$value = $future->value();

foreach ($value as $name => $property) {
    echo $name, ' => ', var_export($property, true), "\n";
}
?>
--EXPECT--
declared => 'changed'
list => NULL
dynamic => 'changed,,argument'
