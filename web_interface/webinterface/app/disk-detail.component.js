System.register(['angular2/core'], function(exports_1) {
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
    var DiskDetailComponent;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            }],
        execute: function() {
            //create metadata with @Component decorator: specify selector name to identify this component's element.
            DiskDetailComponent = (function () {
                function DiskDetailComponent() {
                }
                DiskDetailComponent = __decorate([
                    core_1.Component({
                        selector: 'disk-detail',
                        template: "\n\t\t<!-- Hide the empty detail with ngIf -->\n\t\t<div *ngIf=\"disk\">\n            <h2>{{disk.name}} details</h2>\n\t\t    <div><label>id: </label>{{disk.id}}</div>\n\t\t    <div>\n\t\t\t    <label>name: </label>\n\t\t\t    <div><input [(ngModel)]=\"disk.name\" placeholder=\"name\"></div>\n\t\t    </div>\n\t\t    <div><label>Memory: </label>{{disk.memory}}</div>\n\t\t    <div><label>Speed: </label>{{disk.avgspeed}}</div>\n        </div>\n\t",
                        //Mandatory! target property has to be an input property, or error!
                        inputs: ['disk'] //vgl. app.component.ts --> line 19
                    }), 
                    __metadata('design:paramtypes', [])
                ], DiskDetailComponent);
                return DiskDetailComponent;
            })();
            exports_1("DiskDetailComponent", DiskDetailComponent);
        }
    }
});
//# sourceMappingURL=disk-detail.component.js.map