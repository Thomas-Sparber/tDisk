import	{Disk}				from	'./disk';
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
    disk: Disk;
    sectorimage: DiskImage;
    sectordiskimage: DiskImage;
	
	constructor(
		private _diskService: DiskService,
		private _routeParams: RouteParams) {
	}
	
	ngOnInit() {
        let minornumber = +this._routeParams.get('minornumber');		//route paramater string, id number -> convert string2nr with +
        this._diskService.getDisk(minornumber)
            .subscribe(disk => this.disk = disk);

        this._diskService.getSectorImage(minornumber)
            .subscribe(sectorimage => this.sectorimage = sectorimage);

        this._diskService.getSectorDiskImage(minornumber)
            .subscribe(sectordiskimage => this.sectordiskimage = sectordiskimage);
 
	}
	
	goBack() {
		window.history.back();
    }

    deleteDisk() {  //Aufruf fürs html., könnte sonst wie heißen
        let minornumber = +this._routeParams.get('minornumber');		//route paramater string, id number -> convert string2nr with +
        this._diskService.deleteDisk(minornumber)
            .subscribe(res => alert(res));
    }

}