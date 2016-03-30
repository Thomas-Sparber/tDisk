import	{Component, OnInit}		from	'angular2/core';
import	{Disk}					from	'./disk';
import	{DiskDetailComponent}	from	'./disk-detail.component';
import	{DiskService}			from	'./disk.service';
import	{Router}				from	'angular2/router';
import	{HTTP_PROVIDERS}		from	'angular2/http';

@Component({
    selector: 'my-disks',
	templateUrl: 'app/disks.component.html',
	styleUrls: ['app/disks.component.css'],
	directives: [DiskDetailComponent],
	providers: [HTTP_PROVIDERS]
	})

export class DisksComponent implements OnInit {

	disks: Disk[];
    selectedDisk: Disk;
	errorMessage: string;

	constructor(
		private _router: Router,
		private _diskService: DiskService) {}		//service in a _heroService private variable. Let's use it ( this..)	
	
	ngOnInit() {
		this.getDisks();
	}

	getDisks(){
		//pass our callback function as an argument to the promise's then method:
		this._diskService.getDisks().subscribe(disks => this.disks = disks, error => this.errorMessage = <any>error);
	}
    
 	onSelect(disk: Disk) {
        this.selectedDisk = disk;
    }

	gotoDetail(disk: Disk) {
		let link = ['DiskDetail', {minornumber: disk.minornumber}];	//set a route link parameters array
		this._router.navigate(link);				                //pass the array to the router's navigate method.
	}
/*
	 addDisk (name: string) {
    if (!name) {return;}
    this._diskService.addDisk(name)
                     .subscribe(
                       disk  => this.disks.push(disk),
                       error =>  this.errorMessage = <any>error);
  }*/
	newDisk() {
		this._router.navigate(['NewDisk']);
	}
  
}
