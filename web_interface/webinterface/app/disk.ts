import  {Device}   from    './device';

export interface Disk {
	minornumber: number;
	path: string;
	name: string;
	size: number;
    internal_devices: Device[];
}