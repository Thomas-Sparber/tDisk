import {Component} from 'angular2/core';
import {tDisk} from './tdisk';


@Component({
    selector: 'my-app',
    template: `
        <h1>{{title}}</h1>
		<h2>{{tdisk.name}} details</h2>
		<div><label>id: </label>{{tdisk.id}}</div>
		<div>
			<label>name: </label>
			<div><input [(ngModel)]="tdisk.name" placeholder="name"></div>
		</div>
		<div><label>Memory: </label>{{tdisk.memory}}</div>
		<div><label>Speed: </label>{{tdisk.avgspeed}}</div>
    `,

	})

export class AppComponent {
    title = 'tDisk - boost your memory'
	
	public tdisks = TDISKS;
}

var TDISKS: tDisk[] = [
	{"id": 1, "name": "Superschnell", "memory": 3.5, "avgspeed": 50},
	{"id": 2, "name": "Normal", "memory": 5, "avgspeed": 25},
	{"id": 3, "name": "Supergroß", "memory": 10, "avgspeed": 15}
];

