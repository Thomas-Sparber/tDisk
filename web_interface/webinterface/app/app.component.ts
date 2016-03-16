import {Component} from 'angular2/core';
import {Disk} from './disk';
import {DiskDetailComponent} from './disk-detail.component';
import {DiskService} from './disk.service';
import {OnInit} from 'angular2/core';

@Component({
    selector: 'my-app',
    template: `
        <h1>{{title}}</h1>
        <h2>Current tDisks</h2>
        <ul class="disks">
          <li *ngFor="#disk of disks"
            (click)="onSelect(disk)">
            <span class="badge">{{disk.id}}</span> {{disk.name}}
          </li>
        </ul>
		
		<disk-detail [disk]="selectedDisk"></disk-detail>
    `,
	
	directives: [DiskDetailComponent],
	providers: [DiskService]		//providers array tells Angular to create a fresh instance of the HeroService when it creates a new AppComponent	
	})

export class AppComponent implements OnInit {

	ngOnInit() {
		this.getDisks();
	}
    title = 'tDisk - boost your memory'
	disks: Disk[];
    selectedDisk: Disk;
	
	constructor(private _diskService: DiskService) { }		//service in a _heroService private variable. Let's use it ( this..)
	
	getDisks(){
		//act on the promise when it resolves successfully -> disks to display.
		//pass our callback function as an argument to the promise's then method:
		this._diskService.getDisks().then(disks => this.disks = disks);
	}

 	onSelect(disk: Disk) {
        this.selectedDisk = disk;
    }  

