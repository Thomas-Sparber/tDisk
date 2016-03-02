import {Component} from 'angular2/core';
import {tDisk} from './tdisk';


@Component({
    selector: 'my-app',
    template: `
        <h1>{{title}}</h1>
        <h2>Current tDisk</h2>
        <ul class="tdisks">
          <li *ngFor="#tdisk of tdisks"
            [class.selected]="tdisk === selectedtDisk"
            (click)="onSelect(tdisk)">
            <span class="badge">{{tdisk.id}}</span> {{tdisk.name}}
          </li>
        </ul>

        <div *ngIf="selectedtDisk">
            <h2>{{selectedtDisk.name}} details</h2>
		    <div><label>id: </label>{{selectedtDisk.id}}</div>
		    <div>
			    <label>name: </label>
			    <div><input [(ngModel)]="selectedtDisk.name" placeholder="name"></div>
		    </div>
		    <div><label>Memory: </label>{{selectedtDisk.memory}}</div>
		    <div><label>Speed: </label>{{selectedtDisk.avgspeed}}</div>
        </div>
    `,

	})

export class AppComponent {
    title = 'tDisk - boost your memory'
	
    tdisks = TDISKS;
    selectedtDisk: tDisk;

    onSelect(tdisk: tDisk) {
        this.selectedtDisk = tdisk;
    }
 
}

var TDISKS: tDisk[] = [
	{"id": 1, "name": "Superschnell", "memory": 3.5, "avgspeed": 50},
	{"id": 2, "name": "Normal", "memory": 5, "avgspeed": 25},
	{"id": 3, "name": "Supergroß", "memory": 10, "avgspeed": 15}
];

