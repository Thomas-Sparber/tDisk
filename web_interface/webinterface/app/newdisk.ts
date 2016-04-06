import {Component, OnInit, View}		from	'angular2/core';
import {Disk}					from	'./disk';
import {DiskService}			from	'./disk.service';
import {Router}				    from	'angular2/router';
import {HTTP_PROVIDERS}		    from	'angular2/http';
import {Device}					from	'./device';

@Component({
	//selector:'newdisk'
	templateUrl: 'app/newdisk.html',
	styleUrls: ['app/newdisk.css'],
})



export class NewDisk implements OnInit{	

    devices: Device[];
    errorMessage: string;
    name: string;
    blocksize: number = 16384;
    selecteddevices: Device[] = [];
	hide: bool = true;
   
    constructor(
        private _router: Router,
        private _diskService: DiskService) { }	
	
    ngOnInit() {
        this.getDevices();
    }

    getDevices(){
        this._diskService.getDevices().subscribe(devices => this.devices = devices, error => this.errorMessage = <any>error);
    }

    Save() {
        /*Möglichkeit 1
        let devicestosave: string[];
        for (var i = 0; i < this.selecteddevices.length; i++) {
            devicestosave.push(this.selecteddevices[i].path);
        }
        //this._diskService.createDisk(this.name, this.blocksize, devicestosave);

        let devicestosave: string[];
        this.selecteddevices.forEach(device => devicestosave.push(device.path));
        //this._diskService.createDisk(this.name, this.blocksize, devicestosave);*/

        this._diskService.createDisk(this.name, this.blocksize, this.selecteddevices.map(device => encodeURIComponent(device.path))).subscribe();

    }

    SelectDevice(device: Device) {
	//if device != zugeordnet, dann zuordnbar..?
        this.selecteddevices.push(device),
		//oder hier direkt das device rauslöschen?
		//this.devices.(hide)
		this.hide = !this.hide
		this.devices.filter()
    }
    
}