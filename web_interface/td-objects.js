module.exports = {
	callControlBackend: callControlBackend,
	callTDiskBackend: callTDiskBackend
};

var db = require("./database.js");
var util = require("util");
var config = require("./configuration.json");
var log = require("loglevel");
var fs = require("fs");
var child_process = require('child_process');
var PImage = require('pureimage');
var streams = require('memory-streams');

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

function callControlBackend(command, args, callback){
	var newArgs = [ command ];
	args.forEach(function(arg){ newArgs.push(arg); });
	
	switch(command){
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
		var first = true;
		args.forEach(function(arg){
			if(first)first = false;
			else newArgs.push(arg);
		});
		return callBackend(newArgs, function(result){
			var newDisk = new module.exports.tDisk({ minornumber: result, name: name });
			newDisk.save(function(){
				callback(result);
			});
		});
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
						tDisk.internal_devices.push(info);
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
		var img1 = PImage.make(100,50);
		var ctx = img1.getContext('2d');
		//ctx.setFillStyleRGBA(255,0,0, 0.5);
		//ctx.fillRect(0,0,100,100);
		
		var out = new streams.WritableStream();
		PImage.encodeJPEG(img1, out, function(err) {
			callback('<img width="60" height=60" src="data:image/jpg;base64,' + new Buffer(out.toString()).toString("base64") + '" />');
		});
	});
}

function callBackend(args, callback){
	var waitObject = { processing: true };
	var newArgs = [ "--output-format=json" ];
	args.forEach(function(arg){ newArgs.push(arg); });
	log.debug("Executing " + backendPath + " " + newArgs);
	child_process.execFile(backendPath, newArgs, function(error, stdout, stderr){
		//try{
			stdout = stdout
						.replace("\/n\g", "\\n")
						.replace("\/r\g", "\\r")
						.replace("\/t\g", "\\t")
						.replace("\/f\g", "\\f");

			var parsed = JSON.parse(stdout);

			if(parsed.errors != "")log.error("tDisk backend reported: " + parsed.errors);
			if(parsed.warnings != "")log.warning("tDisk backend reported: " + parsed.warnings);
			if(parsed.messages != "")log.info("tDisk backend reported: " + parsed.messages);
			

			if(parsed.result != null)callback(parsed.result);
			else callback(parsed);
		//}catch(e){
		//	log.debug("Backend didn't report an object. Reason: " + e + ".");
		//	callback(stdout);
		//}
		waitObject.processing = false;
	});
	return waitObject;
}
