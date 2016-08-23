System.register(['@angular/core', '@angular/router', 'ng2-translate/ng2-translate', '../shared/services/setting.service', '../shared/components/drawer/drawer.component', '../shared/components/files/select-file/select-file.component'], function(exports_1, context_1) {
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
    var core_1, router_1, ng2_translate_1, setting_service_1, drawer_component_1, select_file_component_1;
    var SettingsComponent;
    return {
        setters:[
            function (core_1_1) {
                core_1 = core_1_1;
            },
            function (router_1_1) {
                router_1 = router_1_1;
            },
            function (ng2_translate_1_1) {
                ng2_translate_1 = ng2_translate_1_1;
            },
            function (setting_service_1_1) {
                setting_service_1 = setting_service_1_1;
            },
            function (drawer_component_1_1) {
                drawer_component_1 = drawer_component_1_1;
            },
            function (select_file_component_1_1) {
                select_file_component_1 = select_file_component_1_1;
            }],
        execute: function() {
            SettingsComponent = (function () {
                function SettingsComponent(_settingService, _router) {
                    this._settingService = _settingService;
                    this._router = _router;
                }
                /**
                 * Init
                 *
                 */
                SettingsComponent.prototype.ngOnInit = function () {
                    this.id = localStorage.getItem('respond.siteId');
                    this.drawerVisible = false;
                    this.selectVisible = false;
                    this.settings;
                    this.setting = null;
                    this.list();
                };
                /**
                 * Updates the list
                 */
                SettingsComponent.prototype.list = function () {
                    var _this = this;
                    this.reset();
                    this._settingService.list()
                        .subscribe(function (data) { _this.settings = data; }, function (error) { _this.failure(error); });
                };
                /**
                 * Handles the form submission
                 */
                SettingsComponent.prototype.submit = function () {
                    var _this = this;
                    this._settingService.edit(this.settings)
                        .subscribe(function (data) { _this.success(); }, function (error) { _this.failure(error); });
                };
                /**
                 * Shows the select modal
                 */
                SettingsComponent.prototype.showSelect = function (setting) {
                    this.setting = setting;
                    this.selectVisible = true;
                };
                /**
                 * Handles the selection of an image
                 */
                SettingsComponent.prototype.select = function (event) {
                    this.setting.value = 'files/' + event.name;
                    this.selectVisible = false;
                };
                /**
                 * Handles success
                 */
                SettingsComponent.prototype.success = function () {
                    toast.show('success');
                };
                /**
                 * Resets screen
                 */
                SettingsComponent.prototype.reset = function () {
                    this.drawerVisible = false;
                    this.selectVisible = false;
                };
                /**
                 * Sets the setting to active
                 *
                 * @param {Setting} setting
                 */
                SettingsComponent.prototype.setActive = function (setting) {
                    this.selectedSetting = setting;
                    this.list();
                };
                /**
                 * Shows the drawer
                 */
                SettingsComponent.prototype.toggleDrawer = function () {
                    this.drawerVisible = !this.drawerVisible;
                };
                /**
                 * handles error
                 */
                SettingsComponent.prototype.failure = function (obj) {
                    toast.show('failure');
                    if (obj.status == 401) {
                        this._router.navigate(['/login', this.id]);
                    }
                };
                SettingsComponent = __decorate([
                    core_1.Component({
                        selector: 'respond-settings',
                        moduleId: __moduleName,
                        templateUrl: '/app/settings/settings.component.html',
                        providers: [setting_service_1.SettingService],
                        directives: [select_file_component_1.SelectFileComponent, drawer_component_1.DrawerComponent],
                        pipes: [ng2_translate_1.TranslatePipe]
                    }), 
                    __metadata('design:paramtypes', [setting_service_1.SettingService, router_1.Router])
                ], SettingsComponent);
                return SettingsComponent;
            }());
            exports_1("SettingsComponent", SettingsComponent);
        }
    }
});

//# sourceMappingURL=settings.component.js.map
