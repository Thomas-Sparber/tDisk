import	{Disk}				from	'./disk';
import	{Device}			from	'./device';
import	{DiskService}		from	'./disk.service';
import {DiskImage, DiskImageLegend} from './disk-detail-image';
import	{RouteParams}		from	'angular2/router';
import	{Component, OnInit}	from	'angular2/core';

//create metadata with @Component decorator: specify selector name to identify this component's element.
@Component({
	selector: 'disk-detail',
	templateUrl: 'app/disk-detail.component.html',
	styleUrls: ['app/disk-detail.component.css'],
	//Mandatory! target property has to be an input property, or error!
	inputs: ['disk'] //vgl. app.component.ts --> line 19
})

export class DiskDetailComponent implements OnInit {
    minornumber: number;
    disk: Disk;
    sectorimage: DiskImage;
    sectordiskimage: DiskImage;
	totalReadWritten: number;
	
	constructor(
		private _diskService: DiskService,
		private _routeParams: RouteParams) {
	}
	
	ngOnInit() {
        this.minornumber = +this._routeParams.get('minornumber');		//route paramater string, id number -> convert string2nr with +

        this._diskService.getDisk(this.minornumber)
            .subscribe(disk => {
            	this.disk = disk;
				this.totalReadWritten = this.getTotalReadWritten();
			});

        this.loadSectorImage();

        this.loadSectorDiskImage();
	}

    loadSectorImage() {
        this._diskService.getSectorImage(this.minornumber)
            .subscribe(sectorimage => this.sectorimage = sectorimage);
    }

    loadSectorDiskImage() {
        this._diskService.getSectorDiskImage(this.minornumber)
            .subscribe(sectordiskimage => this.sectordiskimage = sectordiskimage);
    }

	getTotalReadWritten() {
		var total: number = 0;
		this.disk.internal_devices.forEach((device: Device) => {
			total += device.bytes_read;
			total += device.bytes_written;
		});
		return total;
	}
	
	goBack() {
		window.history.back();
    }

    deleteDisk() {  //Aufruf f�rs html., k�nnte sonst wie hei�en
        this._diskService.deleteDisk(this.minornumber)
            .subscribe(res => alert(res));
    }

}
