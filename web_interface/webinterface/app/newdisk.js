System.register(['angular2/core', './disk.service', 'angular2/router'], function(exports_1) {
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
                    this.blocksize = 16384;
                    this.selecteddevices = [];
                    this.hide = true;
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
                    this._diskService.createDisk(this.name, this.blocksize, this.selecteddevices.map(function (device) { return encodeURIComponent(device.path); })).subscribe();
                };
                NewDisk.prototype.SelectDevice = function (device) {
                    //if device != zugeordnet, dann zuordnbar..?
                    this.selecteddevices.push(device),
                        //oder hier direkt das device rausl�schen?
                        //this.devices.(hide)
                        this.hide = !this.hide;
                    this.devices.filter();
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
            })();
            exports_1("NewDisk", NewDisk);
        }
    }
});
//# sourceMappingURL=newdisk.js.map