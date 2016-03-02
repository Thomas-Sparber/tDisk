System.register(['angular2/core'], function(exports_1, context_1) {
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
    var core_1;
    var AppComponent, TDISKS;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            }],
        execute: function() {
            AppComponent = (function () {
                function AppComponent() {
                    this.title = 'tDisk - boost your memory';
                    this.tdisks = TDISKS;
                }
                AppComponent.prototype.onSelect = function (tdisk) {
                    this.selectedtDisk = tdisk;
                };
                AppComponent = __decorate([
                    core_1.Component({
                        selector: 'my-app',
                        template: "\n        <h1>{{title}}</h1>\n        <h2>Current tDisk</h2>\n        <ul class=\"tdisks\">\n          <li *ngFor=\"#tdisk of tdisks\"\n            [class.selected]=\"tdisk === selectedtDisk\"\n            (click)=\"onSelect(tdisk)\">\n            <span class=\"badge\">{{tdisk.id}}</span> {{tdisk.name}}\n          </li>\n        </ul>\n\n        <div *ngIf=\"selectedtDisk\">\n            <h2>{{selectedtDisk.name}} details</h2>\n\t\t    <div><label>id: </label>{{selectedtDisk.id}}</div>\n\t\t    <div>\n\t\t\t    <label>name: </label>\n\t\t\t    <div><input [(ngModel)]=\"selectedtDisk.name\" placeholder=\"name\"></div>\n\t\t    </div>\n\t\t    <div><label>Memory: </label>{{selectedtDisk.memory}}</div>\n\t\t    <div><label>Speed: </label>{{selectedtDisk.avgspeed}}</div>\n        </div>\n    ",
                    }), 
                    __metadata('design:paramtypes', [])
                ], AppComponent);
                return AppComponent;
            }());
            exports_1("AppComponent", AppComponent);
            TDISKS = [
                { "id": 1, "name": "Superschnell", "memory": 3.5, "avgspeed": 50 },
                { "id": 2, "name": "Normal", "memory": 5, "avgspeed": 25 },
                { "id": 3, "name": "Supergroß", "memory": 10, "avgspeed": 15 }
            ];
        }
    }
});
//# sourceMappingURL=app.component.js.map