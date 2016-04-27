System.register(['./disk.service', 'angular2/router', 'angular2/core'], function(exports_1, context_1) {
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
    var disk_service_1, router_1, core_1;
    var DiskDetailComponent;
    return {
        setters:[
            function (disk_service_1_1) {
                disk_service_1 = disk_service_1_1;
            },
            function (router_1_1) {
                router_1 = router_1_1;
            },
            function (core_1_1) {
                core_1 = core_1_1;
            }],
        execute: function() {
            //create metadata with @Component decorator: specify selector name to identify this component's element.
            DiskDetailComponent = (function () {
                function DiskDetailComponent(_diskService, _routeParams) {
                    this._diskService = _diskService;
                    this._routeParams = _routeParams;
                }
                DiskDetailComponent.prototype.ngOnInit = function () {
                    var _this = this;
                    var minornumber = +this._routeParams.get('minornumber'); //route paramater string, id number -> convert string2nr with +
                    this._diskService.getDisk(minornumber)
                        .subscribe(function (disk) { return _this.disk = disk; });
                    this._diskService.getSectorImage(minornumber)
                        .subscribe(function (sectorimage) { return _this.sectorimage = sectorimage; });
                    this._diskService.getSectorDiskImage(minornumber)
                        .subscribe(function (sectordiskimage) { return _this.sectordiskimage = sectordiskimage; });
                };
                DiskDetailComponent.prototype.goBack = function () {
                    window.history.back();
                };
                DiskDetailComponent.prototype.deleteDisk = function () {
                    var minornumber = +this._routeParams.get('minornumber'); //route paramater string, id number -> convert string2nr with +
                    this._diskService.deleteDisk(minornumber)
                        .subscribe(function (res) { return alert(res); });
                };
                DiskDetailComponent = __decorate([
                    core_1.Component({
                        selector: 'disk-detail',
                        templateUrl: 'app/disk-detail.component.html',
                        styleUrls: ['app/disk-detail.component.css'],
                        //Mandatory! target property has to be an input property, or error!
                        inputs: ['disk'] //vgl. app.component.ts --> line 19
                    }), 
                    __metadata('design:paramtypes', [disk_service_1.DiskService, router_1.RouteParams])
                ], DiskDetailComponent);
                return DiskDetailComponent;
            }());
            exports_1("DiskDetailComponent", DiskDetailComponent);
        }
    }
});
//# sourceMappingURL=disk-detail.component.js.map