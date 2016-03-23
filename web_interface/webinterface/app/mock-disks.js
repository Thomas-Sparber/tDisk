System.register([], function(exports_1, context_1) {
    "use strict";
    var __moduleName = context_1 && context_1.id;
    var DISKS;
    return {
        setters:[],
        execute: function() {
            exports_1("DISKS", DISKS = [
                { "id": 1, "path": "/dev/td0", "name": "Superschnell", "size": 3.5, "internal_devices": [{ "type": "file", "name": "internal1", "performance": 1 }, { "type": "file", "name": "internal2", "performance": 2 }] },
            ]);
        }
    }
});
//# sourceMappingURL=mock-disks.js.map