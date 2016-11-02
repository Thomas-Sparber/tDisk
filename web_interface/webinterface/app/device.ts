
export interface Device {
    type: string;
    name: string;
    performance: number;
    path: string;
    size: number;
    available: number;
    mounted: boolean;
    mountPoint: string;
    subdevices: Device[];
}