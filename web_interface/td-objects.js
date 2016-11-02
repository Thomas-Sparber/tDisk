module.exports = {
	callControlBackend: callControlBackend,
	callTDiskBackend: callTDiskBackend,
	callFileshare: callFileshare
};

var db = require("./database.js");
var util = require("util");
var config = require("./configuration.json");
var log = require("loglevel");
var fs = require("fs");
var child_process = require('child_process');
var PImage = require('pureimage');
var streams = require('memory-streams');
var os = require("os");

module.exports.waitFor = db.waitFor;

var database = new db.Database(config.database);

function saveLoadedObject(object){
	var saved = {};
	var table = database.getTable(object.table);
	var relations = table.relations;
	if(relations == null)return saved;

	relations.forEach(function(relation){
		if(object[relation.column] instanceof Object){
			saved[relation.column] = object[relation.column];
			object[relation.column] = object[relation.column][relation.target];
		}
	});

	return saved;
}

function restoreLoadedObject(object, savedObject){
	for(var prop in savedObject){
		object[prop] = savedObject[prop];
	}
}

function newTDObject(name, defaultProperty){
	module.exports[name] = function(o){
		this.table = name;

		if(o instanceof Object){
			for(var prop in o){
				if(o[prop] instanceof Object && o[prop].table != null){
					log.debug("Converting " + o[prop].table + " within " + name);
					this[prop] = new module.exports[o[prop].table](o[prop]);
				}else if(typeof o[prop] !== "function"){
					this[prop] = o[prop];
				}
			}
		}else{
			this[defaultProperty] = o;
		}
	}

	util.inherits(module.exports[name], db.DatabaseObject);

	module.exports[name].load = function(callback, filter, relations){
		db.DatabaseObject.load(database, name, function(all){
			var allObjects = [];
			all.forEach(function(o){
				log.debug("Converting " + name);
				allObjects.push(new module.exports[name](o));
			});
			if(callback)callback(allObjects);
		}, filter, null, relations);
	}

	module.exports[name].prototype.load = function(callback, relations){
		var saved = saveLoadedObject(this);
		module.exports[name].super_.prototype.load.apply(this, [database, function(object){
			for(var prop in object){
				if(object[prop] instanceof Object && object[prop].table != null){
					log.debug("Converting " + object[prop].table);
					object[prop] = new module.exports[object[prop].table](object[prop]);
				}
			}
			if(callback)callback(object);
		}, relations]);
		if(this.processing)restoreLoadedObject(this, saved);
	}

	module.exports[name].prototype.save = function(callback){
		var saved = saveLoadedObject(this);
		module.exports[name].super_.prototype.save.apply(this, [database, callback]);
		restoreLoadedObject(this, saved);
	}

	module.exports[name].prototype.remove = function(callback){
		var saved = saveLoadedObject(this);
		module.exports[name].super_.prototype.remove.apply(this, [database, callback]);
		restoreLoadedObject(this, saved);
	}

	//Load relations from other tables to object's table
	database.tables.forEach(function(table){
		if(table.relations != null){
			var hasRelation = table.relations.find(function(element, index, array){ return element.table == name });
			table.relations.forEach(function(relation){
				if(relation.table == name){
					//Relation function (get) for connection tables. e.g User -> User_Group
					log.debug("Relation function: " + name + "." + "get" + table.name + "s");
					module.exports[name].prototype["get" + table.name + "s"] = function(callback, filter, relations){
						this.processing = true;
						if(filter == null)filter = {};
						var newFilter = JSON.parse(JSON.stringify(filter));
						newFilter[relation.column] = this[relation.target];
						module.exports[table.name].load(function(objects){
							this.processing = false;
							if(callback != null)callback(objects);
						}.bind(this), newFilter, relations);
					}

					//Relation function (set) for connection tables. e.g User -> User_Group
					log.debug("Relation function: " + name + "." + "set" + table.name + "s");
					module.exports[name].prototype["set" + table.name + "s"] = function(objects, callback){
						this.processing = true;
						var pending = 0;

						var finished = function(){
							pending--;
							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(null);
							}
						}

						var filter = {};
						filter[relation.column] = this[relation.target];
						database.remove(table.name, filter, function(err){
							pending++;
							objects.forEach(function(object){
								if(!(object instanceof Object) || object.table == null){
									object = new module.exports[table.name](object);
								}
								object[relation.column] = this[relation.target];
								object.save(function(err){
									finished();
								}.bind(this));
							}.bind(this));
							pending--;

							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(null);
							}
						}.bind(this));
					}

					//Relation function (add) for connection tables. e.g User -> User_Group
					log.debug("Relation function: " + name + "." + "add" + table.name + "s");
					module.exports[name].prototype["add" + table.name + "s"] = function(objects, callback){
						this.processing = true;
						var pending = 0;

						var finished = function(){
							pending--;
							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(null);
							}
						}

						pending++;
						objects.forEach(function(object){
							if(!(object instanceof Object) || object.table == null){
								object = new module.exports[table.name](object);
							}
							object[relation.column] = this[relation.target];
							object.save(function(err){
								finished();
							}.bind(this));
						}.bind(this));
						pending--;

						if(pending == 0){
							this.processing = false;
							if(callback != null)callback(null);
						}
					}

					//Relation function (add) for connection tables. e.g User -> User_Group
					log.debug("Relation function: " + name + "." + "add" + table.name);
					module.exports[name].prototype["add" + table.name] = function(object, callback){
						this.processing = true;

						if(!(object instanceof Object) || object.table == null){
							object = new module.exports[table.name](object);
						}
						object[relation.column] = this[relation.target];
						object.save(function(err){
							this.processing = false;
							if(callback != null){
								callback(null);
							}
						}.bind(this));
					}
				}else if(hasRelation != null){
					//Relation function (get) for connected tables. e.g User -> Group
					log.debug("Relation function: " + name + "." + "get" + relation.table + "s");
					module.exports[name].prototype["get" + relation.table + "s"] = function(callback, relations){
						this.processing = true;
						var newFilter = {};
						newFilter[hasRelation.column] = this[hasRelation.target];
						module.exports[table.name].load(function(objects){
							log.debug(objects.length + " objects loaded for " + table.name + " (" + hasRelation.column + " = " + this[hasRelation.target] + ")");
							var requestedObjects = [];
							var pending = 0;
							var finished = function(object){
								pending--;
								if(pending == 0){
									this.processing = false;
									if(callback != null)callback(requestedObjects)
								}
							}.bind(this);
							pending++;
							objects.forEach(function(object){
								pending++;
								var o = new module.exports[relation.table]();
								o[relation.target] = object[relation.column];
								o.load(finished, relations);
								requestedObjects.push(o);
							});
							pending--;
							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(requestedObjects)
							}
						}.bind(this), newFilter, false);
					}

					//Relation function (set) for connected tables. e.g User -> Group
					log.debug("Relation function: " + name + "." + "set" + relation.table + "s");
					module.exports[name].prototype["set" + relation.table + "s"] = function(objects, callback){
						this.processing = true;
						var pending = 0;

						var finished = function(){
							pending--;
							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(null);
							}
						}

						var filter = {};
						filter[hasRelation.column] = this[hasRelation.target];
						database.remove(table.name, filter, function(err){
							pending++;
							objects.forEach(function(object){
								if(!(object instanceof Object) || object.table == null){
									object = new module.exports[relation.table](object);
								}
								var doSave = function(){
									var newObject = new module.exports[table.name]();
									newObject[hasRelation.column] = this[hasRelation.target];
									newObject[relation.column] = object[relation.target];
									newObject.save(function(err){
										finished();
									}.bind(this));
								}.bind(this);
								if(object[relation.target] == null){
									object.load(function(o){
										doSave();
									}.bind(this), false);
								}else{
									doSave();
								}
							}.bind(this));
							pending--;

							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(null);
							}
						}.bind(this));
					}

					//Relation function (add) for connected tables. e.g User -> Group
					log.debug("Relation function: " + name + "." + "add" + relation.table + "s");
					module.exports[name].prototype["add" + relation.table + "s"] = function(objects, callback){
						this.processing = true;
						var pending = 0;

						var finished = function(){
							pending--;
							if(pending == 0){
								this.processing = false;
								if(callback != null)callback(null);
							}
						}

						pending++;
						objects.forEach(function(object){
							if(!(object instanceof Object) || object.table == null){
								object = new module.exports[relation.table](object);
							}
							var doSave = function(){
								var newObject = new module.exports[table.name]();
								newObject[hasRelation.column] = this[hasRelation.target];
								newObject[relation.column] = object[relation.target];
								newObject.save(function(err){
									finished();
								}.bind(this));
							}.bind(this);
							if(object[relation.target] == null){
								object.load(function(o){
									doSave();
								}.bind(this), false);
							}else{
								doSave();
							}
						}.bind(this));
						pending--;

						if(pending == 0){
							this.processing = false;
							if(callback != null)callback(null);
						}
					}

					//Relation function (add) for connected tables. e.g User -> Group
					log.debug("Relation function: " + name + "." + "add" + relation.table);
					module.exports[name].prototype["add" + relation.table] = function(object, callback){
						this.processing = true;
						
						if(!(object instanceof Object) || object.table == null){
							object = new module.exports[relation.table](object);
						}
						var doSave = function(){
							var newObject = new module.exports[table.name]();
							newObject[hasRelation.column] = this[hasRelation.target];
							newObject[relation.column] = object[relation.target];
							newObject.save(function(err){
								this.processing = false;
								if(callback != null){
									callback(null);
								}
							}.bind(this));
						}.bind(this);
						if(object[relation.target] == null){
							object.load(function(o){
								doSave();
							}.bind(this), false);
						}else{
							doSave();
						}
					}
				}
			});
		}
	});
}

for(var i = 0; i < database.tables.length; i++){
	newTDObject(database.tables[i].name, database.tables[i].columns[0].name);
}

var backendPath = null;
var files = [ "../backend/tdisk", "../backend/tdisk.exe" ];
for(var i = 0; i < files.length; i++){
	try {
		fs.accessSync(files[i], fs.X_OK);
		backendPath = files[i];
		log.info("tDisk backend is " + backendPath);
		break;
	}catch(e){}
}

var filesharePath = null;
var files = [ "../backend/fileshare", "../backend/fileshare.exe" ];
for(var i = 0; i < files.length; i++){
	try {
		fs.accessSync(files[i], fs.X_OK);
		filesharePath = files[i];
		log.info("Filesahre backend is " + filesharePath);
		break;
	}catch(e){}
}

function callControlBackend(command, args, callback){
	var newArgs = [ command ];
	args.forEach(function(arg){ newArgs.push(arg); });
	
	switch(command){
	case "get_tdisk_name":
		callback(os.hostname());
		break;
	case "get_devices":
		var waitObject = { processing: true };
		callBackend(newArgs, function(devices){
			if(!(devices instanceof Array)){
				log.warn("Result of backend is not an array: " + typeof(devices));
				callback("");
				waitObject.processing = false;
				return;
			}
			var diskWaitObject = { processing: false };
			devices.forEach(function(device){
				if(device.path.startsWith("/dev/td")){
					var tDisk = new module.exports.tDisk({ minornumber: device.path.substring(7) });
					diskWaitObject = module.exports.waitFor([ diskWaitObject, tDisk ], function(){
						log.debug("tDisk "+tDisk.minornumber+" name loaded: "+tDisk.name);
						device.name = tDisk.name;
					});
				}
			});
			module.exports.waitFor([ diskWaitObject ], function(){
				callback(devices);
			});
		});
		return waitObject;
		break;
	case "get_tdisks":
		var waitObject = { processing: true };
		callBackend(newArgs, function(tDisks){
			if(!(tDisks instanceof Array)){
				log.warn("Result of backend is not an array: " + typeof(tDisks));
				callback("");
				waitObject.processing = false;
				return;
			}
			var result = [];
			var wait = [];
			tDisks.forEach(function(tDisk){
				var loaded = new module.exports.tDisk({ minornumber: tDisk.minornumber });
				loaded.load(function(){
					tDisk.name = loaded.name;
				});
				wait.push(loaded);
				result.push(tDisk);
			});
			module.exports.waitFor(wait, function(){
				callback(result);
				waitObject.processing = false;
			});
		});
		return waitObject;
	case "create":
		var newArgs = [ command ];
		var name = args[0];
		for(var i = 1; i < args.length; i++){
			newArgs.push(args[i]);
		}

		var minornumber;
		var wait = callBackend(newArgs, function(result){
			minornumber = result;
		});

		var saveWait = { processing: true }
		wait = module.exports.waitFor(wait, function(){
			var newDisk = new module.exports.tDisk({ minornumber: minornumber, name: name });
			newDisk.save(function(){
				saveWait.processing = false;
			});
		});

		var waitPostCreate = { processing: true };
		var mountPath;
		wait = module.exports.waitFor([ wait, saveWait ], function(){
			callBackend([ "tdisk_post_create", minornumber ], function(result){
				log.debug("Post create reported: "+result);
				mountPath = result;
				waitPostCreate.processing = false;
			});
		});

		wait = module.exports.waitFor([ wait, waitPostCreate ], function(){
			callFileshare("create", [ name, mountPath ], function(result){
				if(result != "")log.warn("Creating the fileshare for the new tDisk gave the following error: " + result);
				callback(minornumber);
			});
		});

		return wait;
	case "remove":
		var minornumber = args[0];

		var shareWait = { processing: true };
		var tDisk = new module.exports.tDisk({ minornumber: minornumber });
		tDisk.load(function(){
			callFileshare("remove", [ tDisk.name ], function(result){
				shareWait.processing = false;
			});
		});

		var preRemoveWait = { processing: true };
		module.exports.waitFor(shareWait, function(){
			var wait = callBackend([ "tdisk_pre_remove", minornumber ], function(result){
				if(result != "")log.warn("tDisk Backend reported an error on pre remove: " + result);
				preRemoveWait.processing = false;
			});
		});

		var wait = { processing: true };
		module.exports.waitFor(preRemoveWait, function(){
			callBackend(newArgs, function(result){
				log.debug("Post create reported: "+result);
				callback("");
				wait.processing = false;
			});
		});

		return wait;
	default:
		return callBackend(newArgs, callback);
	}
}

function callTDiskBackend(command, tdisk, args, callback){
	var newArgs = [ command, tdisk ];
	args.forEach(function(arg){ newArgs.push(arg); });
	
	switch(command){
	case "get_tdisk":
		var waitObject = { processing: true };
		callBackend(newArgs, function(tDisk){
			if(!(tDisk instanceof Object)){
				log.warn("Result of backend is not an object: " + typeof(tDisk));
				callback("");
				waitObject.processing = false;
				return;
			}
			var wait = [];
			var loaded = new module.exports.tDisk({ minornumber: tDisk.minornumber });
			loaded.load(function(){
				tDisk.name = loaded.name;
			});
			wait.push(loaded);
			tDisk.internal_devices = [];
			var w = callBackend([ "get_internal_devices_count", tDisk.minornumber ], function(devicesCount){
				for(var device = 1; device <= devicesCount; device++){
					var newW = callBackend([ "get_device_info", tDisk.minornumber, device ], function(info){
						if(!(info instanceof Object)){
							console.log("Internal device info is not an object as expected: " + typeof(info) + ": " + info);
							return;
						}
						info.performance = (info.performance.avg_read_time_cycles + info.performance.avg_write_time_cycles) / 2;
						tDisk.internal_devices[info.disk-1] = info;
					});
					wait.push(newW);
				}
			});
			wait.push(w);
			module.exports.waitFor(wait, function(){
				callback(tDisk);
				waitObject.processing = false;
			});
		});
		return waitObject;
	case "sector_image":
		getSectorImage(tdisk, args, callback);
		break;
	default:
		return callBackend(newArgs, callback);
	}
}

function getSectorImage(tdisk, args, callback){
	callBackend([ "get_all_sector_indices", tdisk ], function(sectors){
		if(!(sectors instanceof Array)) {
			log.error("Sectors is not an array as expected: " + typeof(sectors) + ": " + sectors);
			callback({ data: "" });
			return;
		}

		var width = 1000;
		var height = 100;
	
		var img1 = PImage.make(width, height);
		var ctx = img1.getContext('2d');
		var buffer = new Array(width);
		
		ctx._fillColor = "0xFFFFFFFF";
		ctx.fillRect(0, 0, width-1, height-1);
		
		var createDiskColor = function(num, colors){
			var a = 1;
			var b = 0;
			while(num > 0){
				num--;
				if(a == 1)b++;
				else b += 2;
				if(b >= Math.pow(3, a)){
					a++;
					b = 1;
				}
			}

			var h = b / Math.pow(3, a);
			var s = 1;
			var v = 1;
			var r, g, b, i, f, p, q, t;
			i = Math.floor(h * 6);
			f = h * 6 - i;
			p = v * (1 - s);
			q = v * (1 - f * s);
			t = v * (1 - (1 - f) * s);
			switch (i % 6) {
				case 0: r = v, g = t, b = p; break;
				case 1: r = q, g = v, b = p; break;
				case 2: r = p, g = v, b = t; break;
				case 3: r = p, g = q, b = v; break;
				case 4: r = t, g = p, b = v; break;
				case 5: r = v, g = p, b = q; break;
			}
			return {
				r: Math.round(r * 255),
				g: Math.round(g * 255),
				b: Math.round(b * 255)
			};
		};
		
		var lowAccessColor =  { r: 0,   g:   0, b:   0 };
		var highAccessColor = { r: 255, g:   0, b:   0 };
		var noDiskColor =     { r: 100, g: 100, b: 100 };
		var diskColors = [];
		var sectorsCount = sectors.length;
		var sectorsCountUsed = 0;
		var maxAccessCount = 0;
		var minAccessCount = Number.MAX_VALUE;
		sectors.forEach(function(sector){
			if(sector.physical_sector.disk != 0)
			{
				if(sector.physical_sector.access_count > maxAccessCount)maxAccessCount = sector.physical_sector.access_count;
				if(sector.physical_sector.access_count < minAccessCount)minAccessCount = sector.physical_sector.access_count;
				if(sector.logical_sector > sectorsCountUsed)sectorsCountUsed = sector.logical_sector;
			}
			while(sector.physical_sector.disk > diskColors.length)diskColors.push(createDiskColor(diskColors.length, diskColors));
		});
		
		var functions = {
			access_count: function(sector){
				var x = parseInt(sector.logical_sector * width / sectorsCountUsed);
				var acc = (sector.physical_sector.access_count-minAccessCount) / (maxAccessCount-minAccessCount);
				
				var color;
				if(sector.physical_sector.disk == 0 || !sector.physical_sector.used){
					color = noDiskColor;
				}else{
					color = {
						r: parseInt(lowAccessColor.r + (highAccessColor.r - lowAccessColor.r) * acc),
						g: parseInt(lowAccessColor.g + (highAccessColor.g - lowAccessColor.g) * acc),
						b: parseInt(lowAccessColor.b + (highAccessColor.b - lowAccessColor.b) * acc)
					};
				}
				if(buffer[x] == null)buffer[x] = new Array();
				buffer[x].push(color);
			},
			
			disks: function(sector){
				var x = parseInt(sector.logical_sector * width / sectorsCountUsed);
				
				var color = null;
				if(sector.physical_sector.disk == 0)color = noDiskColor;
				else color = diskColors[sector.physical_sector.disk-1];

				if(buffer[x] == null)buffer[x] = new Array();
				buffer[x].push(color);
			},
			
			access_sorted: function(sector){
				var x = parseInt(sector.access_sorted_index * width / sectorsCountUsed);
				var acc = sector.physical_sector.access_count / maxAccessCount;

				var color;
				if(sector.physical_sector.disk == 0){
					color = noDiskColor;
				}else{
					color = {
						r : parseInt(lowAccessColor.r + (highAccessColor.r - lowAccessColor.r) * acc),
						g : parseInt(lowAccessColor.g + (highAccessColor.g - lowAccessColor.g) * acc),
						b : parseInt(lowAccessColor.b + (highAccessColor.b - lowAccessColor.b) * acc),
					};
				}

				if(buffer[x] == null)buffer[x] = new Array();
				buffer[x].push(color);
			}
		};
		
		if(args.length == 0)args.push("access_count");
		if(functions[args[0]] == null){
			log.warn("Invalid image type " + args[0] + " using default: access_count");
			args[0] = "access_count";
		}

		for(var i = sectors.length-1; i >= 0; i--){
			functions[args[0]](sectors[i]);
		}
		
		var legend = [];
		switch(args[0]){
		case "access_count":
			legend = [
				{ color: "#" + new Buffer([ highAccessColor.r, highAccessColor.g, highAccessColor.b ]).toString("hex"), name: maxAccessCount },
				{ color: "#" + new Buffer([ lowAccessColor.r, lowAccessColor.g, lowAccessColor.b ]).toString("hex"), name: minAccessCount },
				{ color: "#" + new Buffer([ noDiskColor.r, noDiskColor.g, noDiskColor.b ]).toString("hex"), name: "Unused" }
			];
			break;
		case "disks":
			for(var i = 0; i < diskColors.length; i++){
				legend.push({ color: "#" + new Buffer([ diskColors[i].r, diskColors[i].g, diskColors[i].b ]).toString("hex"), name: i });
			}
			break;
		case "access_sorted":
			legend = [
				{ color: "#" + new Buffer([ highAccessColor.r, highAccessColor.g, highAccessColor.b ]).toString("hex"), name: maxAccessCount },
				{ color: "#" + new Buffer([ lowAccessColor.r, lowAccessColor.g, lowAccessColor.b ]).toString("hex"), name: minAccessCount },
				{ color: "#" + new Buffer([ noDiskColor.r, noDiskColor.g, noDiskColor.b ]).toString("hex"), name: "Unused" }
			];
			break;
		}

		var buf = new Buffer(4);
		for(var x = 0; x < buffer.length; x++){
			//b[0] = 0;//buffer[x][0].r;// != null ? buffer[x].r : 0;
			//b[1] = 0;//buffer[x][0].g;// != null ? buffer[x].g : 0;
			//b[2] = 0;//buffer[x][0].b;// != null ? buffer[x].b : 0;

			var len;
			var r = 0, g = 0, b = 0;
			if(buffer[x] == null){
				buf[0] = noDiskColor.r;
				buf[1] = noDiskColor.g;
				buf[2] = noDiskColor.b;
				buf[3] = 0;
			}else{
				for(len = 0; len < buffer[x].length; len++){
					r += buffer[x][len].r;
					g += buffer[x][len].g;
					b += buffer[x][len].b;
				}
				buf[0] = parseInt(r / buffer[x].length);
				buf[1] = parseInt(g / buffer[x].length);
				buf[2] = parseInt(b / buffer[x].length);
				buf[3] = 255;
			}

			ctx._strokeColor = "0x" + buf.toString("hex");
				
			ctx.beginPath();
			ctx.moveTo(x, 0);
			ctx.lineTo(x, height);
			ctx.stroke();
		};
		
		var out = new streams.WritableStream();
		PImage.encodeJPEG(img1, out, function(err) {
		    callback({ legend: legend, data: 'data:image/jpeg;base64,' + out.toBuffer().toString("base64") });
		});
	});
}

var dataBuffer = {
	backend: {
		get_all_sector_indices: {
			interval: 10000,
			lastUpdate: 0,
			data: null,
			waitObject: null
		}
	},
	fileshare: {
	}
}

function callBackend(args, callback){
	if(dataBuffer.backend[args[0]] != null){
		var isUpToDate = Date.now() - dataBuffer.backend[args[0]].lastUpdate < dataBuffer.backend[args[0]].interval;
		var isProcessing = dataBuffer.backend[args[0]].waitObject != null && dataBuffer.backend[args[0]].waitObject.processing == true;
		if(isUpToDate || isProcessing){
			log.debug("Using data buffer for " + args[0]);
			module.exports.waitFor(dataBuffer.backend[args[0]].waitObject, function(){
				callback(dataBuffer.backend[args[0]].data);
			});
			return dataBuffer.backend[args[0]].waitObject;
		}
	}

	var waitObject = { processing: true };
	var newArgs = [ "--output-format=json" ];
	args.forEach(function(arg){ newArgs.push(arg); });

	if(dataBuffer.backend[args[0]] != null){
		dataBuffer.backend[args[0]].waitObject = waitObject;
	}

	log.debug("Executing " + backendPath + " " + newArgs);
	child_process.execFile(backendPath, newArgs, { maxBuffer: 1024*1024*500 }, function(error, stdout, stderr){
		var result = null;

		try{
			result = JSON.parse(stdout);
		}catch(e){
			log.debug("Backend didn't report an object. Reason: " + e + ".");
			result = stdout;
		}

		if(result.errors != "")log.error("tDisk backend reported: " + result.errors);
		if(result.warnings != "")log.warn("tDisk backend reported: " + result.warnings);
		if(result.messages != "")log.info("tDisk backend reported: " + result.messages);

		if(dataBuffer.backend[args[0]] != null){
			if(result.result != null)dataBuffer.backend[args[0]].data = result.result;
			else dataBuffer.backend[args[0]].data = result.messages;

			dataBuffer.backend[args[0]].lastUpdate = Date.now();
		}

		if(result.result != null)callback(result.result);
		else callback(result.messages);
		waitObject.processing = false;
	});

	return waitObject;
}

function callFileshare(command, args, callback){
	if(dataBuffer.fileshare[args[0]] != null){
		var isUpToDate = Date.now() - dataBuffer.fileshare[args[0]].lastUpdate < dataBuffer.fileshare[args[0]].interval;
		var isProcessing = dataBuffer.fileshare[args[0]].waitObject != null && dataBuffer.fileshare[args[0]].waitObject.processing == true;
		if(isUpToDate || isProcessing){
			log.debug("Using data buffer for " + args[0]);
			module.exports.waitFor(dataBuffer.fileshare[args[0]].waitObject, function(){
				callback(dataBuffer.fileshare[args[0]].data);
			});
			return dataBuffer.fileshare[args[0]].waitObject;
		}
	}

	var waitObject = { processing: true };
	var newArgs = [ "--output-format=json", command ];
	args.forEach(function(arg){ newArgs.push(arg); });

	if(dataBuffer.fileshare[args[0]] != null){
		dataBuffer.fileshare[args[0]].waitObject = waitObject;
	}

	log.debug("Executing " + filesharePath + " " + newArgs);
	child_process.execFile(filesharePath, newArgs, { maxBuffer: 1024*1024*500 }, function(error, stdout, stderr){
		var result = null;

		try{
			result = JSON.parse(stdout);
		}catch(e){
			log.debug("Fileshare didn't report an object. Reason: " + e + ".");
			result = stdout;
		}

		if(result.errors != "")log.error("Fileshare reported: " + result.errors);
		if(result.warnings != "")log.warn("Fileshare reported: " + result.warnings);
		if(result.messages != "")log.info("Fileshare reported: " + result.messages);

		if(dataBuffer.fileshare[args[0]] != null){
			if(result.result != null)dataBuffer.fileshare[args[0]].data = result.result;
			else dataBuffer.fileshare[args[0]].data = result.messages;

			dataBuffer.fileshare[args[0]].lastUpdate = Date.now();
		}

		if(result.result != null)callback(result.result);
		else callback(result.messages);
		waitObject.processing = false;
	});

	return waitObject;
}
