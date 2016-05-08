import	{Component, OnInit}		from	'angular2/core';
import	{Fileshare}				from	'./fileshare';
import	{FileshareService}		from	'./fileshare.service';
import	{Router}				from	'angular2/router';
import	{HTTP_PROVIDERS}		from	'angular2/http';

@Component({
    selector: 'fileshare',
	templateUrl: 'app/fileshare.component.html',
	styleUrls: ['app/disks.component.css'],
	providers: [HTTP_PROVIDERS]
	})

export class FileshareComponent implements OnInit { 

	fileshares: String[];
	errorMessage: string;

	
	
	constructor(
		private _router: Router,
		private _fileshareService: FileshareService) {}
		
	ngOnInit() {
		this.listFileshares();
	}		
		
	listFileshares(){
		this._fileshareService.listFileshares().subscribe(fileshares => this.fileshares = fileshares, error => this.errorMessage = <any>error);
	}	
}