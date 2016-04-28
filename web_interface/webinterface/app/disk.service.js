System.register(['angular2/core', 'angular2/http', 'rxjs/Observable'], function(exports_1, context_1) {
    "use strict";
    var __moduleName = context_1 && context_1.id;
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
    var DiskService;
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
            DiskService = (function () {
                function DiskService(http) {
                    this.http = http;
                }
                DiskService.prototype.handleError = function (error) {
                    console.error(error);
                    return Observable_1.Observable.throw(error.json().error || 'Server error');
                };
                DiskService.prototype.getDisks = function () {
                    return this.http.get('request/control/get_tdisks')
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                DiskService.prototype.getDisk = function (minornumber) {
                    return this.http.get('/request/tdisk/' + minornumber + '/get_tdisk')
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                DiskService.prototype.deleteDisk = function (minornumber) {
                    return this.http.get('/request/control/remove/' + minornumber)
                        .map(function (res) { return res.json(); }) //string Antwort vom http => Weitergabe als Ergebnis
                        .catch(this.handleError);
                };
                DiskService.prototype.getDevices = function () {
                    return this.http.get('/request/control/get_devices')
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                DiskService.prototype.createDisk = function (name, blocksize, devices) {
                    return this.http.get('/request/control/create/' + name + '/' + blocksize + '/' + devices.join('/'))
                        .map(function (res) { return res.json(); })
                        .catch(this.handleError);
                };
                DiskService.prototype.getSectorImage = function (minornumber) {
                    return this.http.get('/request/tdisk/' + minornumber + '/sector_image')
                        .map(function (res) { return res.json().data; })
                        .catch(this.handleError);
                };
                DiskService.prototype.getSectorDiskImage = function (minornumber) {
                    return this.http.get('/request/tdisk/' + minornumber + '/sector_image/disks')
                        .map(function (res) { return res.json().data; })
                        .catch(this.handleError);
                };
                DiskService = __decorate([
                    core_1.Injectable(), 
                    __metadata('design:paramtypes', [http_1.Http])
                ], DiskService);
                return DiskService;
            }());
            exports_1("DiskService", DiskService);
        }
    }
});
//# sourceMappingURL=disk.service.js.map