System.register(['angular2/core', 'angular2/http', 'rxjs/Observable'], function(exports_1) {
    var __decorate = (this && this.__decorate) || function (decorators, target, key, desc) {
        var c = arguments.length, r = c < 3 ? target : desc === null ? desc = Object.getOwnPropertyDescriptor(target, key) : desc, d;
        if (typeof Reflect === "object" && typeof Reflect.decorate === "function") r = Reflect.decorate(decorators, target, key, desc);
        else for (var i = decorators.length - 1; i >= 0; i--) if (d = decorators[i]) r = (c < 3 ? d(r) : c > 3 ? d(target, key, r) : d(target, key)) || r;
        return c > 3 && r && Object.defineProperty(target, key, r), r;
    };
    var __metadata = (this && this.__metadata) || function (k, v) {
        if (typeof Reflect === "object" && typeof Reflect.metadata === "function") return Reflect.metadata(k, v);
    };
    var core_1, http_1, Observable_1;
    var FileshareService;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            },
            function (http_1_1) {
                http_1 = http_1_1;
            },
            function (Observable_1_1) {
                Observable_1 = Observable_1_1;
            }],
        execute: function() {
            FileshareService = (function () {
                function FileshareService(http) {
                    this.http = http;
                }
                FileshareService.prototype.handleError = function (error) {
                    console.error(error);
                    return Observable_1.Observable.throw(error.json().error || 'Server error');
                };
                FileshareService.prototype.listFileshares = function () {
                    return this.http.get('request/control/list_fileshares')
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                FileshareService.prototype.getFileshareDetail = function (name) {
                    return this.http.get('request/control/list_fileshare/' + encodeURIComponent(name))
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                FileshareService.prototype.createFileshare = function (name, path, description) {
                    return this.http.get('/request/control/create/' + encodeURIComponent(name) + '/' + path + '/' + description)
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                FileshareService.prototype.removeFileshare = function (name) {
                    return this.http.get('/request/control/remove/' + encodeURIComponent(name))
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                FileshareService = __decorate([
                    core_1.Injectable(), 
                    __metadata('design:paramtypes', [http_1.Http])
                ], FileshareService);
                return FileshareService;
            })();
            exports_1("FileshareService", FileshareService);
        }
    }
});
//# sourceMappingURL=fileshare.service.js.map