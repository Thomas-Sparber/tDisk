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
    blocksize: number = 2097152;
    selecteddevices: Device[] = [];
	active: boolean = false;
   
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

        this._diskService.createDisk(this.name, this.blocksize, this.selecteddevices.map(device => encodeURIComponent(device.path))).subscribe(minornumber => {
                this._router.navigate(['DiskDetail', { minornumber: minornumber }]);
            });

    }

    SelectDevice(device:Device) {
		this.active = true;
        this.selecteddevices.push(device),
        this.devices = this.devices.filter(d => d != device);   //filter (=einblend)function erstellt neues arry, filtert elemente raus die innerhalb der ( ) true ergben
    }

    DeselectDevice(device: Device) {
        this.devices.push(device),
                                                       //filter(d .. device elemente => vergleichen. Nimm alle devices die != dem aktuell angeklickten sind
            this.selecteddevices = this.selecteddevices.filter(d => d != device);   //filter function erstellt neues arry, filtert elemente raus die innerhalb der ( ) true ergben
			//wenn der array nicht leer is dann........... active?

       /* if (this.selecteddevices.length == 0)
            this.active = false;*/

        this.active = this.selecteddevices.length != 0;
    }    
}
