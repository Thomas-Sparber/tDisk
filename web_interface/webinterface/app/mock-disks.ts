import {Disk} from './disk';

export var DISKS: Disk[] = [
   { "id": 1, "path": "/dev/td0", "name": "Superschnell", "size": 3.5, "internal_devices": [{ "type": "file", "name": "internal1", "performance": 1 }, { "type": "file", "name": "internal2", "performance": 2 }]},
	//{"id": 2, "path": "/dev/td1", "name": "Normal", "size": 5, "internal_devices": "array?"},
	//{"id": 3, "path": "/dev/td2", "name": "Supergroß", "size": 10, "internal_devices": "array?"}
];
