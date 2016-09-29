import {Device} from './device';
import {Disk} from './disk';
import {DiskImage, DiskImageLegend} from './disk-detail-image';
import {Injectable} from 'angular2/core';
import {Http, Response} from 'angular2/http';
import {Observable}     from 'rxjs/Observable'

@Injectable()
export class DiskService {

    constructor(private http: Http) { }

    private handleError(error: Response) {
        console.error(error);
        return Observable.throw(error.json().error || 'Server error');
    }

    getDisks() {				//The consumer doesn't know how the service gets the data. Our HeroService could get Hero data from anywhere. It could get the data from a web service or local storage or from a mock data source.				
        return this.http.get('request/control/get_tdisks')
        //return this.http.get('app/fakedata.json')
            .map(res => <Disk[]>res.json())
            .catch(this.handleError);
    }

    getDisk(minornumber: number) {
        return this.http.get('/request/tdisk/' + minornumber + '/get_tdisk')
            .map(res => <Disk>res.json())
            .catch(this.handleError);	
    }

    deleteDisk(minornumber: number) {
        return this.http.get('/request/control/remove/' + minornumber)
            .map(res => <string>res.json())    //string Antwort vom http => Weitergabe als Ergebnis
            .catch(this.handleError);	  
    }

    getDevices() {
        return this.http.get('/request/control/get_devices')
            .map(res => <Device[]>res.json())
            .catch(this.handleError);
    }

    createDisk(name: string, blocksize: number, devices: string[]) {
        return this.http.get('/request/control/create/' + name + '/' + blocksize + '/' + devices.join('/'))
            .map(res => <number>res.json())
            .catch(this.handleError);
    }

    getSectorImage(minornumber: number) {
        return this.http.get('/request/tdisk/' + minornumber + '/sector_image')
            .map(res => <DiskImage>res.json())
            .catch(this.handleError);
    }

    getSectorDiskImage(minornumber: number) {
        return this.http.get('/request/tdisk/' + minornumber + '/sector_image/disks')
            .map(res => <DiskImage>res.json())
            .catch(this.handleError);
    }

}
