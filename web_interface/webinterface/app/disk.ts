import  {internaldevices}   from    './internaldevices';

export interface Disk {
	minornumber: number;
	path: string;
	name: string;
	size: number;
    internal_devices: internaldevices[];
}