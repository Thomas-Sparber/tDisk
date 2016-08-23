System.register(['@angular/core', 'ng2-translate/ng2-translate', '../../../../shared/services/page.service', '../../../../shared/services/route.service'], function(exports_1, context_1) {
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
    var core_1, ng2_translate_1, page_service_1, route_service_1;
    var RemovePageComponent;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            },
            function (ng2_translate_1_1) {
                ng2_translate_1 = ng2_translate_1_1;
            },
            function (page_service_1_1) {
                page_service_1 = page_service_1_1;
            },
            function (route_service_1_1) {
                route_service_1 = route_service_1_1;
            }],
        execute: function() {
            RemovePageComponent = (function () {
                function RemovePageComponent(_pageService, _routeService) {
                    this._pageService = _pageService;
                    this._routeService = _routeService;
                    this._visible = false;
                    this.onCancel = new core_1.EventEmitter();
                    this.onUpdate = new core_1.EventEmitter();
                    this.onError = new core_1.EventEmitter();
                }
                Object.defineProperty(RemovePageComponent.prototype, "visible", {
                    get: function () { return this._visible; },
                    set: function (visible) {
                        // set visible
                        this._visible = visible;
                    },
                    enumerable: true,
                    configurable: true
                });
                Object.defineProperty(RemovePageComponent.prototype, "page", {
                    set: function (page) {
                        // set visible
                        this.model = page;
                    },
                    enumerable: true,
                    configurable: true
                });
                /**
                 * Init pages
                 */
                RemovePageComponent.prototype.ngOnInit = function () {
                };
                /**
                 * Hides the modal
                 */
                RemovePageComponent.prototype.hide = function () {
                    this._visible = false;
                    this.onCancel.emit(null);
                };
                /**
                 * Submits the form
                 */
                RemovePageComponent.prototype.submit = function () {
                    var _this = this;
                    this._pageService.remove(this.model.url)
                        .subscribe(function (data) { _this.success(); }, function (error) { _this.onError.emit(error); });
                };
                /**
                 * Handles a successful submission
                 */
                RemovePageComponent.prototype.success = function () {
                    this._visible = false;
                    this.onUpdate.emit(null);
                };
                __decorate([
                    core_1.Input(), 
                    __metadata('design:type', Boolean), 
                    __metadata('design:paramtypes', [Boolean])
                ], RemovePageComponent.prototype, "visible", null);
                __decorate([
                    core_1.Input(), 
                    __metadata('design:type', Object), 
                    __metadata('design:paramtypes', [Object])
                ], RemovePageComponent.prototype, "page", null);
                __decorate([
                    core_1.Output(), 
                    __metadata('design:type', Object)
                ], RemovePageComponent.prototype, "onCancel", void 0);
                __decorate([
                    core_1.Output(), 
                    __metadata('design:type', Object)
                ], RemovePageComponent.prototype, "onUpdate", void 0);
                __decorate([
                    core_1.Output(), 
                    __metadata('design:type', Object)
                ], RemovePageComponent.prototype, "onError", void 0);
                RemovePageComponent = __decorate([
                    core_1.Component({
                        selector: 'respond-remove-page',
                        moduleId: __moduleName,
                        templateUrl: '/app/shared/components/pages/remove-page/remove-page.component.html',
                        providers: [page_service_1.PageService, route_service_1.RouteService],
                        pipes: [ng2_translate_1.TranslatePipe]
                    }), 
                    __metadata('design:paramtypes', [page_service_1.PageService, route_service_1.RouteService])
                ], RemovePageComponent);
                return RemovePageComponent;
            }());
            exports_1("RemovePageComponent", RemovePageComponent);
        }
    }
});

//# sourceMappingURL=remove-page.component.js.map
