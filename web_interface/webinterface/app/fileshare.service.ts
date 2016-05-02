import {Fileshare} from './fileshare';
import {Injectable} from 'angular2/core';
import {Http, Response} from 'angular2/http';
import {Observable}     from 'rxjs/Observable';


@Injectable()
export class FileshareService {

    constructor(private http: Http) { }

    private handleError(error: Response) {
        console.error(error);
        return Observable.throw(error.json().error || 'Server error');
    }

    listFileshares() {
        return this.http.get('request/control/list_fileshares')
            .map(res => <string[]>res.json())
            .catch(this.handleError);
    }

    getFileshareDetail(name: string) {
        return this.http.get('request/control/list_fileshare/' + encodeURIComponent(name))
            .map(res => <string[]>res.json())
            .catch(this.handleError);
    }

}
