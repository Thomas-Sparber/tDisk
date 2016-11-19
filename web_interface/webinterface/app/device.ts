
export interface Device {
    type: string;
    name: string;
    performance: number;
    path: string;
    size: number;
    bytes_read: number;
    bytes_written: number;
    available: number;
    mounted: boolean;
    mountPoint: string;
    subdevices: Device[];
}
