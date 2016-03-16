System.register(['angular2/core', './disk-detail.component', './disk.service'], function(exports_1) {
    var __decorate = (this && this.__decorate) || function (decorators, target, key, desc) {
        var c = arguments.length, r = c < 3 ? target : desc === null ? desc = Object.getOwnPropertyDescriptor(target, key) : desc, d;
        if (typeof Reflect === "object" && typeof Reflect.decorate === "function") r = Reflect.decorate(decorators, target, key, desc);
        else for (var i = decorators.length - 1; i >= 0; i--) if (d = decorators[i]) r = (c < 3 ? d(r) : c > 3 ? d(target, key, r) : d(target, key)) || r;
        return c > 3 && r && Object.defineProperty(target, key, r), r;
    };
    var __metadata = (this && this.__metadata) || function (k, v) {
        if (typeof Reflect === "object" && typeof Reflect.metadata === "function") return Reflect.metadata(k, v);
    };
    var core_1, disk_detail_component_1, disk_service_1;
    var AppComponent;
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
            }],
        execute: function() {
            AppComponent = (function () {
                function AppComponent(_diskService) {
                    this._diskService = _diskService;
                    this.title = 'tDisk - boost your memory';
                } //service in a _heroService private variable. Let's use it ( this..)
                AppComponent.prototype.ngOnInit = function () {
                    this.getDisks();
                };
                AppComponent.prototype.getDisks = function () {
                    var _this = this;
                    //act on the promise when it resolves successfully -> disks to display.
                    //pass our callback function as an argument to the promise's then method:
                    this._diskService.getDisks().then(function (disks) { return _this.disks = disks; });
                };
                AppComponent.prototype.onSelect = function (disk) {
                    this.selectedDisk = disk;
                };
                AppComponent = __decorate([
                    core_1.Component({
                        selector: 'my-app',
                        template: "\n        <h1>{{title}}</h1>\n        <h2>Current tDisks</h2>\n        <ul class=\"disks\">\n          <li *ngFor=\"#disk of disks\"\n            (click)=\"onSelect(disk)\">\n            <span class=\"badge\">{{disk.id}}</span> {{disk.name}}\n          </li>\n        </ul>\n\t\t\n\t\t<disk-detail [disk]=\"selectedDisk\"></disk-detail>\n    ",
                        directives: [disk_detail_component_1.DiskDetailComponent],
                        providers: [disk_service_1.DiskService] //providers array tells Angular to create a fresh instance of the HeroService when it creates a new AppComponent	
                    }), 
                    __metadata('design:paramtypes', [disk_service_1.DiskService])
                ], AppComponent);
                return AppComponent;
            })();
            exports_1("AppComponent", AppComponent);
        }
    }
});
//# sourceMappingURL=app.component.js.map