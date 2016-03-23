import {Disk} from './disk';
import {Injectable} from 'angular2/core';
import {DISKS} from './mock-disks';
import {Http, Response} from 'angular2/http';
import {Observable}     from 'rxjs/Observable'

@Injectable() //atm empty ;) best practise to add decorator anyway
export class DiskService {
	
	constructor (private http: Http) {}
	
	private handleError (error: Response) {
		console.error(error);
		return Observable.throw(error.json().error || 'Server error');
	}
	
	getDisks() {				//The consumer doesn't know how the service gets the data. Our HeroService could get Hero data from anywhere. It could get the data from a web service or local storage or from a mock data source.				
		//return this.http.get("request/control/get_tdisks")
		return this.http.get('app/fakedata.json')
            .map(res => <Disk[]> res.json().data)
            .catch(this.handleError);			
	}
	
	getDisk(id: number) {
		//return this.http.get("request/control/get_tdisk/"+id)
		return Promise.resolve(DISKS).then(
		disks => disks.filter(disk => disk.id === id)[0]
	}
}


