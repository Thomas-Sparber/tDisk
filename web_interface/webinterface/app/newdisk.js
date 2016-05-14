System.register(['angular2/core', './disk.service', 'angular2/router'], function(exports_1, context_1) {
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
    var core_1, disk_service_1, router_1;
    var NewDisk;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            },
            function (disk_service_1_1) {
                disk_service_1 = disk_service_1_1;
            },
            function (router_1_1) {
                router_1 = router_1_1;
            }],
        execute: function() {
            NewDisk = (function () {
                function NewDisk(_router, _diskService) {
                    this._router = _router;
                    this._diskService = _diskService;
                    this.blocksize = 2097152;
                    this.selecteddevices = [];
                    this.active = false;
                }
                NewDisk.prototype.ngOnInit = function () {
                    this.getDevices();
                };
                NewDisk.prototype.getDevices = function () {
                    var _this = this;
                    this._diskService.getDevices().subscribe(function (devices) { return _this.devices = devices; }, function (error) { return _this.errorMessage = error; });
                };
                NewDisk.prototype.Save = function () {
                    /*M�glichkeit 1
                    let devicestosave: string[];
                    for (var i = 0; i < this.selecteddevices.length; i++) {
                        devicestosave.push(this.selecteddevices[i].path);
                    }
                    //this._diskService.createDisk(this.name, this.blocksize, devicestosave);
            
                    let devicestosave: string[];
                    this.selecteddevices.forEach(device => devicestosave.push(device.path));
                    //this._diskService.createDisk(this.name, this.blocksize, devicestosave);*/
                    var _this = this;
                    this._diskService.createDisk(this.name, this.blocksize, this.selecteddevices.map(function (device) { return encodeURIComponent(device.path); })).subscribe(function (minornumber) {
                        _this._router.navigate(['DiskDetail', { minornumber: minornumber }]);
                    });
                };
                NewDisk.prototype.SelectDevice = function (device) {
                    this.active = true;
                    this.selecteddevices.push(device),
                        this.devices = this.devices.filter(function (d) { return d != device; }); //filter (=einblend)function erstellt neues arry, filtert elemente raus die innerhalb der ( ) true ergben
                };
                NewDisk.prototype.DeselectDevice = function (device) {
                    this.devices.push(device),
                        //filter(d .. device elemente => vergleichen. Nimm alle devices die != dem aktuell angeklickten sind
                        this.selecteddevices = this.selecteddevices.filter(function (d) { return d != device; }); //filter function erstellt neues arry, filtert elemente raus die innerhalb der ( ) true ergben
                    //wenn der array nicht leer is dann........... active?
                    /* if (this.selecteddevices.length == 0)
                         this.active = false;*/
                    this.active = this.selecteddevices.length != 0;
                };
                NewDisk = __decorate([
                    core_1.Component({
                        //selector:'newdisk'
                        templateUrl: 'app/newdisk.html',
                        styleUrls: ['app/newdisk.css'],
                    }), 
                    __metadata('design:paramtypes', [router_1.Router, disk_service_1.DiskService])
                ], NewDisk);
                return NewDisk;
            }());
            exports_1("NewDisk", NewDisk);
        }
    }
});
//# sourceMappingURL=newdisk.js.map