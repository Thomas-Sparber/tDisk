import {Component} from 'angular2/core';
import {Disk} from './disk';


//create metadata with @Component decorator: specify selector name to identify this component's element.
@Component({
	selector: 'disk-detail',
	template: `
		<!-- Hide the empty detail with ngIf -->
		<div *ngIf="disk">
            <h2>{{disk.name}} details</h2>
		    <div><label>id: </label>{{disk.id}}</div>
		    <div>
			    <label>name: </label>
			    <div><input [(ngModel)]="disk.name" placeholder="name"></div>
		    </div>
		    <div><label>Memory: </label>{{disk.memory}}</div>
		    <div><label>Speed: </label>{{disk.avgspeed}}</div>
        </div>
	`,
	
	//Mandatory! target property has to be an input property, or error!
	inputs: ['disk'] //vgl. app.component.ts --> line 19
})


//Export class, make it available for other components
export class DiskDetailComponent {
	disk: Disk;

}