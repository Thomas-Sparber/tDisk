System.register(['angular2/core', './disk-detail.component', './disk.service', 'angular2/router', 'angular2/http'], function(exports_1, context_1) {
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
    var core_1, disk_detail_component_1, disk_service_1, router_1, http_1;
    var DisksComponent;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            },
            function (disk_detail_component_1_1) {
                disk_detail_component_1 = disk_detail_component_1_1;
            },
            function (disk_service_1_1) {
                disk_service_1 = disk_service_1_1;
            },
            function (router_1_1) {
                router_1 = router_1_1;
            },
            function (http_1_1) {
                http_1 = http_1_1;
            }],
        execute: function() {
            DisksComponent = (function () {
                function DisksComponent(_router, _diskService) {
                    this._router = _router;
                    this._diskService = _diskService;
                } //service in a _heroService private variable. Let's use it ( this..)	
                DisksComponent.prototype.ngOnInit = function () {
                    this.getDisks();
                };
                DisksComponent.prototype.getDisks = function () {
                    var _this = this;
                    //pass our callback function as an argument to the promise's then method:
                    this._diskService.getDisks().subscribe(function (disks) { return _this.disks = disks; }, function (error) { return _this.errorMessage = error; });
                };
                DisksComponent.prototype.onSelect = function (disk) {
                    this.selectedDisk = disk;
                };
                DisksComponent.prototype.gotoDetail = function (disk) {
                    var link = ['DiskDetail', { minornumber: disk.minornumber }]; //set a route link parameters array
                    this._router.navigate(link); //pass the array to the router's navigate method.
                };
                /*
                     addDisk (name: string) {
                    if (!name) {return;}
                    this._diskService.addDisk(name)
                                     .subscribe(
                                       disk  => this.disks.push(disk),
                                       error =>  this.errorMessage = <any>error);
                  }*/
                DisksComponent.prototype.newDisk = function () {
                    this._router.navigate(['NewDisk']);
                };
                DisksComponent = __decorate([
                    core_1.Component({
                        selector: 'my-disks',
                        templateUrl: 'app/disks.component.html',
                        styleUrls: ['app/disks.component.css'],
                        directives: [disk_detail_component_1.DiskDetailComponent],
                        providers: [http_1.HTTP_PROVIDERS]
                    }), 
                    __metadata('design:paramtypes', [router_1.Router, disk_service_1.DiskService])
                ], DisksComponent);
                return DisksComponent;
            }());
            exports_1("DisksComponent", DisksComponent);
        }
    }
});
//# sourceMappingURL=disks.component.js.map