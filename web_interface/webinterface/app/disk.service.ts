import {Disk} from './disk';
import {Injectable} from 'angular2/core';
import {DISKS} from './mock-disks';

@Injectable() //atm empty ;) best practise to add decorator anyway
export class DiskService {
	getDisks() {				//The consumer doesn't know how the service gets the data. Our HeroService could get Hero data from anywhere. It could get the data from a web service or local storage or from a mock data source.				
		return Promise.resolve(DISKS);	// Promise = asynchronous technique, e.g. waiting for server response, not immediately displaying disks..			
	}
}


