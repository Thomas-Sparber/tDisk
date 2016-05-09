module.exports = {
	Database: Database,
	DatabaseObject: DatabaseObject,
	waitFor: waitFor
};

var Definition = require("./database.json");
var log = require("loglevel");

var drivers = new Object();

function compareTables(oldTable, newTable){
	//Check key length
	if(oldTable.key.length != newTable.key.length){
		log.debug("New table of " + oldTable.name + " has different key length: " + oldTable.key.length + "/" + newTable.key.length);
		return false;
	}

	//Check column count
	if(oldTable.columns.length != newTable.columns.length){
		log.debug("New table of " + oldTable.name + " has different amount of columns: " + oldTable.columns.length + "/" + newTable.columns.length);
		return false;
	}

	//Check key
	for(var i = 0; i < newTable.key.length; i++){
		if(oldTable.key.find(function(element, index, array){ return element == newTable.key[i]; }) == null){
			log.debug("Primary key for table " + oldTable + " changed: new key " + newTable.key[i]);
			return false;
		}
	}

	//Check columns
	for(var i = 0; i < newTable.columns.length; i++){
		var oldColumn = oldTable.columns.find(function(element, index, array){
			if(element.name == newTable.columns[i].name)return true;
			return false;
		});
		if(oldColumn == null){
			log.debug("Columns for table " + oldTable.name + " changed: new column " + newTable.columns[i].name);
			return false;
		}

		if(oldColumn.type.toLowerCase() != newTable.columns[i].type.toLowerCase()){
			log.debug("Column " + newTable.columns[i].name + " for table " + oldTable.name + " changed: type " + oldColumn.type + " != " + newTable.columns[i].type);
			return false;
		}

		if(oldColumn.optional != newTable.columns[i].optional){
			log.debug("Column " + newTable.columns[i].name + " for table " + oldTable.name + " changed: optional " + oldColumn.optional + " != " + newTable.columns[i].optional);
			return false;
		}
	}

	return true;
}

/* SQLite 3 driver */
drivers["sqlite"] = {
	driver: require("sqlite3").verbose(),

	connect: function(parameters){
		if(parameters.file == null)throw new TypeError("Database driver sqlite needs the parameter \"file\"");
		this.db = new this.driver.Database(parameters.file);
	},

	createCopyTable: function(table, complete){
		var exists = false;
		var oldTable = { name: table.name, columns: [], key: [] };
		this.execute("PRAGMA table_info(" + table.name + ");", null, function(err, column){
			exists = true;
			oldTable.columns.push({
				name: column.name,
				type: column.type,
				optional: !column
			});
			if(column.pk)oldTable.key.push(column.name);
		}.bind(this), function(err, row){
			if(exists){
				log.info("Table " + table.name + " exists");
				if(!compareTables(oldTable, table)){
					log.info("...but need to re-create it");
					this.db.serialize(function(){
						oldTable.name += "_temp"
						this.renameTable(table.name, oldTable.name);
						this.createTable(table);
						this.copyTable(oldTable, table);
						this.dropTable(oldTable.name, function(err){
							if(complete)complete("copied");
						}.bind(this));
					}.bind(this));
				}else{
					if(complete)complete("existed");
				}
			}else{
				log.info("Table " + table.name + " does not exist. Creating...");
				this.createTable(table, function(err){
					if(complete)complete("created");
				}.bind(this));
			}
		}.bind(this));
	},

	createTable: function(table, complete){
		var stmt = "CREATE TABLE " + table.name + "(";

		//Columns
		for(var i = 0; i < table.columns.length; i++){
			stmt += table.columns[i].name + " " + table.columns[i].type;
			if(!table.columns[i].optional)stmt += " NOT NULL";
			stmt += ", ";
		}

		//Keys
		stmt += "PRIMARY KEY(" + table.key.join() + "));";
		this.execute(stmt, null, null, function(err, ret){
			if(complete != null)complete(err);
		}.bind(this));
	},

	renameTable: function(name, newName, complete){
		this.execute("ALTER TABLE " + name + " RENAME TO " + newName + ";", null, null, complete);
	},

	copyTable: function(oldTable, newTable, complete){
		//Find common columns
		var commonColumns = [];
		oldTable.columns.forEach(function(column){
			var c = newTable.columns.find(function(element, index, array){
				return (column.name == element.name);
			});
			if(c != null)commonColumns.push(c.name);
		}.bind(this));

		//Copy common column's data
		if(commonColumns.length == 0){
			log.debug("All clumns for table " + newTable + " changed. Can't take over anything");
			if(complete != null)complete(null);
		}else{
			var stmt = "INSERT INTO " + newTable.name + "(" + commonColumns.join() + ") SELECT " + commonColumns.join() + " FROM " + oldTable.name + ";";
			this.execute(stmt, null, null, complete);
		}
	},

	dropTable: function(table, complete){
		this.execute("DROP TABLE " + table + ";", null, null, complete);
	},

	save: function(type, object, complete){
		var columns = [];
		var values = [];
		var questionmarks = [];

		for(var c in object){
			columns.push(c);
			values.push(object[c]);
			questionmarks.push("?");
		}

		var stmt = "INSERT OR REPLACE INTO " + type + "(" + columns.join() + ") VALUES (" + questionmarks.join() + ");";
		this.execute(stmt, values, null, complete);
	},

	load: function(type, callback, filter, each){
		var values = [];
		var stmt = "SELECT * FROM " + type;
		if(filter != null){
			if(filter instanceof Object){
				var first = true;
				for(var o in filter){
					if(first){
						stmt += " WHERE " + o + "=?";
						first = false;
					}else stmt += " AND " + o + "=?";
					values.push(filter[o]);
				}
			}else{
				stmt += " WHERE " + filter;
			}
		}
		stmt += ";";

		this.execute(stmt, values, function(err, row){
			if(each != null)each(row);
		}, function(err, row){
			if(callback != null)callback(err);
		});
	},

	remove: function(type, filter, callback){
		var values = [];
		var stmt = "DELETE FROM " + type;
		if(filter != null){
			if(filter instanceof Object){
				var first = true;
				for(var o in filter){
					if(first){
						stmt += " WHERE " + o + "=?";
						first = false;
					}else stmt += " AND " + o + "=?";
					values.push(filter[o]);
				}
			}else{
				stmt += " WHERE " + filter;
			}
		}
		stmt += ";";

		this.execute(stmt, values, null, function(err, row){
			if(callback != null)callback(err);
		});
	},

	execute: function(stmt, data, callback, complete){
		log.debug("Executing: " + stmt + (data != null ? " "+data : ""));

		if(data == null) data = [];
		if(callback == null)callback = function(err, row){};

		var s = this.db.prepare(stmt);
		s.each(data, callback, complete);
		s.finalize();
	}
};

function Database(parameters, logLevel){
	this.driver = null;

	var driverFound = false;
	for(var d in drivers){
		if(d == parameters.driver){
			this.driver = drivers[d];
			this.driver.connect(parameters);
			driverFound = true;
			break;
		}
	}

	if(!driverFound)throw new TypeError("Driver " + parameters.driver + " does not exist");

	this.tables = createConfiguration(this.driver, function(err){
		this.loaded = true;
	}.bind(this));
}

function createConfiguration(driver, complete){
	var configuration = JSON.parse(JSON.stringify(Definition));
	var pending = 0;
	var finished = function(err){
		pending--;
		if(pending == 0 && complete){
			complete(null);
		}
	}.bind(this);

	pending++;
	configuration.forEach(function(table){
		if(table.name == null)throw new TypeError("Error in database configuration: table doesn't have a name");
		if(table.columns == null)throw new TypeError("Error in database configuration: table " + table.name + " doesn't have columns");

		for(var i = 0; i < table.columns.length; i++){
			if(!(table.columns[i] instanceof Object))table.columns[i] = { name: table.columns[i] };	//Convert to object
			if(table.columns[i].name == null)throw new TypeError("Column " + i + " in table " + table.name + " doesn't have a name");
			if(table.columns[i].type == null)table.columns[i].type = "text";
			if(table.columns[i].optional == null)table.columns[i].optional = false;
		}

		//Create default key => first column
		if(table.key == null)table.key = [ table.columns[0].name ];

		pending++;
		driver.createCopyTable(table, function(status){
			if(status == "created"){
				if(table.defaultData != null){
					for(var i = 0; i < table.defaultData.length; i++){
						pending++;
						driver.save(table.name, table.defaultData[i], finished);
					}
				}
			}
			finished(null);
		}.bind(this));
	});
	pending--;

	if(pending == 0 && complete){
		complete(null);
	}
	return configuration;
}

Database.prototype.waitForLoaded = function(fn){
	if(!this.loaded){
		setTimeout(function(){
			this.waitForLoaded(fn);
		}.bind(this), 100);
		return;
	}

	fn();
}

Database.prototype.save = function(type, object, complete){
	this.waitForLoaded(function(){
		if(!checkObject(this, type, object)){
			log.warn("Can't insert object of type " + type + ": database definition mismatch");
			if(complete)complete("Can't insert object of type " + type + ": database definition mismatch");
			return;
		}

		this.driver.save(type, object, complete);
	}.bind(this));
}

Database.prototype.load = function(type, callback, filter, each){
	this.waitForLoaded(function(){
		var allObjects = [];
		this.driver.load(type, function(err){
			if(callback != null)callback(allObjects);
		}, filter, function(object){
			allObjects.push(object);
			if(each != null)each(object);
		});
	}.bind(this));
}

Database.prototype.remove = function(type, filter, complete){
	this.waitForLoaded(function(){
		this.driver.remove(type, filter, complete);
	}.bind(this));
}

function checkObject(database, type, object){
	var table = database.getTable(type);
	if(table == null){
		log.debug("Table " + type + " does not exist");
		return false;
	}

	//Check required columns
	for(var i = 0; i < table.columns.length; i++){
		if(!table.columns[i].optional && object[table.columns[i].name] == null){
			log.debug("Required column " + table.columns[i].name + " not provided for object " + type);
			return false;
		}
	}

	//Check if all properties exist
	for(var prop in object){
		var column = table.columns.find(function(element, index, array){
			if(element.name.toLowerCase() == prop)return true;
			return false;
		});

		if(column == null){
			log.debug("Column " + prop + " does not exist in table " + type);
			return false;
		}
	}

	return true;
}

Database.prototype.getTable = function(tableName){
	for(var i = 0; i < this.tables.length; i++){
		if(this.tables[i].name == tableName)return this.tables[i];
	}
	return null;
}

function DatabaseObject(table, data){
	this.table = table;
	this.processing = false;

	if(data != null){
		for(var prop in data){
			this[prop] = data[prop];
		}
	}
}

function shouldIgnore(o, prop){
	var element = [ "table", "processing" ].find(function(element, index, array){
		return prop == element;
	});
	return (element != null) || (typeof o[prop] === "function");
}

DatabaseObject.load = function(db, type, callback, filter, each, relations){
	if(relations == null)relations = true;
	var loadedObjects = [];
	db.load(type, function(objects){
		var pending = 0;
		var allObjects = [];
		var finished = function(object){
			allObjects.push(object);
			if(each != null)each(object);
			pending--;
			if(pending == 0 && callback != null){
				callback(allObjects);
			}
		}

		pending++;
		objects.forEach(function(object){
			object = new DatabaseObject(type, object);
			pending++;
			saveLoadedObject(loadedObjects, object);
			if(relations)loadSubobjects(object, db, finished, loadedObjects);
			else finished(object);
		});
		pending--;

		if(pending == 0 && callback != null)callback(allObjects);
	}, filter);
}

DatabaseObject.prototype.load = function(db, callback, relations){
	this.processing = true;
	if(relations == null)relations = true;
	loadInternal(this, db, function(object){
		this.processing = false;
		if(callback != null)callback(object);
	}.bind(this), relations, []);
}

function loadInternal(object, db, callback, relations, loadedObjects){
	var filter = new Object();
	for(var prop in object){
		if(!shouldIgnore(object, prop)){
			if(object[prop] instanceof Object){
				var found = false;
				var table = db.getTable(object.table);
				if(table.relations != null){
					table.relations.forEach(function(relation){
						if(relation.column == prop){
							found = true;
							filter[prop] = object[prop][relation.target];
						}
					}.bind(object));
				}
				if(!found)log.warn("Column " + prop + " is already loaded but didn't find a relation in " + object.table);
			}else{
				filter[prop] = object[prop];
			}
		}
	}
	db.load(object.table, function(o){
		if(o[0] == null){
			for(var prop in filter){
				object[prop] = null;
			}
			if(callback != null)callback(object);
		}else{
			for(var prop in o[0]){
				object[prop] = o[0][prop];
			}
			saveLoadedObject(loadedObjects, object);
			if(relations)loadSubobjects(object, db, callback, loadedObjects);
			else if(callback != null)callback(object);
		}
	}.bind(object), filter);
}

function loadSubobjects(object, db, callback, loadedObjects){
	var pending = 0;
	var finished = function(err){
		pending--;
		if(pending == 0 && callback){
			callback(object);
		}
	}

	//Load relations from object's table to other tables
	var table = db.getTable(object.table);
	if(table == null)log.warn("Table " + object.table + " not found: " + JSON.stringify(object));

	pending++;
	if(table.relations != null){
		table.relations.forEach(function(relation){
			var o = new DatabaseObject(relation.table, { [relation.target]: object[relation.column] });
			var l = getLoadedObject(loadedObjects, o);
			if(l == null){
				pending++;
				object[relation.column] = o;
				loadInternal(object[relation.column], db, finished, true, loadedObjects);
			}else{
				log.debug("Not loading object " + relation.table + " because it is already loaded");
				object[relation.column] = l;
			}
		}.bind(object));
	}
	pending--;

	if(pending == 0 && callback != null){
		callback(object);
	}
}

function getLoadedObject(loadedObjects, o){
	for(var i = 0; i < loadedObjects.length; i++){
		var matches = true;
		for(var prop in o){
			if(typeof o[prop] === "function")continue;
			if(o[prop] != loadedObjects[i][prop]){
				//console.log(prop + " doesn't match --> " + o[prop] + " != " + loadedObjects[i][o]);
				matches = false;
				break;
			}
		}
		if(matches)return loadedObjects[i];
	}
	return null;
}

function saveLoadedObject(loadedObjects, o){
	loadedObjects.push(o);
}

DatabaseObject.prototype.save = function(db, callback){
	this.processing = true;
	var o = new Object();
	for(var prop in this){
		if(!shouldIgnore(this, prop))o[prop] = this[prop];
	}
	db.save(this.table, o, function(err){
		this.processing = false;
		if(callback != null)callback(err);
	}.bind(this));
}

DatabaseObject.prototype.remove = function(db, callback){
	this.processing = true;
	var o = new Object();
	for(var prop in this){
		if(!shouldIgnore(this, prop))o[prop] = this[prop];
	}
	db.remove(this.table, o, function(err){
		this.processing = false;
		if(callback != null)callback(err);
	}.bind(this));
}

function waitFor(what, callback){
	var waitObject = { processing: true };
	waitForHelper(what, callback, waitObject);
	return waitObject;
}

function waitForHelper(what, callback, waitObject){
	if(what instanceof Array){
		var finished = true;
		for(var i = 0; i < what.length; i++)
		{
			if(what[i].processing)
			{
				finished = false;
				break;
			}
		}
		if(finished){
			//To avoid race conditions the callback is allowed to be
			//executed before the status is changed
			callback();
			waitObject.processing = false;
		}else{
			setTimeout(function(){
				waitForHelper(what, callback, waitObject);
			}, 100);
		}
	}else{
		if(what.processing)
		{
			setTimeout(function(){
				waitForHelper(what, callback, waitObject);
			}, 100);
		}else{
			//To avoid race conditions the callback is allowed to be
			//executed before the status is changed
			callback();
			waitObject.processing = false;
		}
	}
}
