<?php
class ClosureParent {
    public static function unbound(): Closure {
        return static fn (): array => [self::class, static::class];
    }

    public function bound(): Closure {
        return fn (): array => [self::class, static::class, get_class($this)];
    }
}

class ClosureChild extends ClosureParent {}
