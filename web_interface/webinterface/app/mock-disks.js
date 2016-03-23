System.register([], function(exports_1) {
    var DISKS;
    return {
        setters:[],
        execute: function() {
            exports_1("DISKS", DISKS = [
                { "id": 1, "path": "/dev/td0", "name": "Superschnell", "size": 3.5, "internal_devices": "array?" },
                { "id": 2, "path": "/dev/td1", "name": "Normal", "size": 5, "internal_devices": "array?" },
                { "id": 3, "path": "/dev/td2", "name": "Supergroß", "size": 10, "internal_devices": "array?" }
            ]);
        }
    }
});
//# sourceMappingURL=mock-disks.js.map