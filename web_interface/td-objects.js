module.exports = {};

var db = require("./database.js");
var util = require('util');
var config = require("./configuration.json");
var log = require("loglevel");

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
					this[prop] = new module.exports[o[prop].table](o[prop]);
				}else{
					this[prop] = o[prop];
				}
			}
		}else{
			this[defaultProperty] = o;
		}
	}

	util.inherits(module.exports[name], db.DatabaseObject);

	module.exports[name].load = function(callback, filter, relations){
		var allObjects = [];
		db.DatabaseObject.load(database, name, function(all){
			if(callback)callback(allObjects);
		}, filter, function(o){
			allObjects.push(new module.exports[name](o));
		}, relations);
	}

	module.exports[name].prototype.load = function(callback, relations){
		var saved = saveLoadedObject(this);
		module.exports[name].super_.prototype.load.apply(this, [database, function(object){
			for(var prop in object){
				if(object[prop] instanceof Object && object[prop].table != null){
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
				}else if(hasRelation != null){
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
								if(pending == 0 && callback){
									this.processing = false;
									callback(requestedObjects)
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
							if(pending == 0 && callback){
								this.processing = false;
								callback(requestedObjects)
							}
						}.bind(this), newFilter, false);
					}
				}
			});
		}
	});
}

for(var i = 0; i < database.tables.length; i++){
	newTDObject(database.tables[i].name, database.tables[i].columns[0].name);
}
