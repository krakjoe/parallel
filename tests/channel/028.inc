<?php
#[AllowDynamicProperties]
class ChannelDynamicMessage {
    public string $declared = 'declared';
    public ?array $list = null;
    public int $uninitialized;
    protected int $number = 1;
}
