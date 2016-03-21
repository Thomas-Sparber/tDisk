var express = require('express');
var log = require("loglevel");

log.setLevel("debug");
var td = require("./td-objects.js");

var app = express();

/*var u = new td.User("tom");

u.setUsergroups( [] );

var wait = td.waitFor(u, function(){
	u.addUsergroup( "Admins" );
});

wait = td.waitFor([ wait,u ], function(){
	u.addUsergroup( "Powerusers" );
});

wait = td.waitFor([ wait,u ], function(){
	u.addUsergroup( "Users" );
});

var loadedGroups;
wait = td.waitFor([ wait,u ], function(){
	u.getUsergroups(function(groups){
		loadedGroups = groups;
	});
});

wait = td.waitFor([ wait,u ], function(){
	console.log(loadedGroups);
});*/



/*var ug = new td.User_Usergroup({ user: "tom", usergroup: "Admins" });
ug.load(function(){
	console.log(ug);
});*/

app.use(express.static(__dirname + '/webinterface'));

app.get("/request/control/:command*", function(req, res, next){
	var command = req.params.command;
	if(command == "get_tdisks"){
		res.json([{ id: 4, name: "Disk4", memory: 1235, avgspeed: 1243543 }]);
		return;
	}
	log.debug("Control request: " + command + " (" + req.params[0] + ")");
	next();
});

app.get("/request/control/:command/:arg1", function(req, res){
    var command = req.params.command;
	var arg1 = req.params.arg1;
	if(command == "get_tdisk"){
		res.json({ id: 4, name: "Disk4", memory: 1235, avgspeed: 1243543 });
		return;
	}
	td.callBackend([ command, arg1 ], function(result){
		res.json(result);
	});
});

app.get("/request/control/:command/:arg1/:arg2", function(req, res){
    var command = req.params.command;
	var arg1 = req.params.arg1;
	var arg2 = req.params.arg2;
	td.callBackend([ command, arg1, arg2 ], function(result){
		res.json(result);
	});
});

app.get("/request/control/:command/:arg1/:arg2:arg3", function(req, res){
    var command = req.params.command;
	var arg1 = req.params.arg1;
	var arg2 = req.params.arg2;
	var arg2 = req.params.arg3;
	td.callBackend([ command, arg1, arg2, arg3 ], function(result){
		res.json(result);
	});
});




app.get("/request/tdisk/:tdisk/:command*", function(req, res, next){
	var tdisk = req.params.tdisk;
	var command = req.params.command;
	log.debug("tDisk " + tdisk + " request: " + command + " (" + req.params[0] + ")");
	next();
});

app.get("/request/tdisk/:tdisk/:command", function(req, res, next){
	var tdisk = req.params.tdisk;
	var command = req.params.command;
	td.callBackend([ command, tdisk ], function(result){
		res.json(result);
	});
});

app.get("/request/tdisk/:tdisk/:command/:arg1", function(req, res, next){
	var tdisk = req.params.tdisk;
	var command = req.params.command;
	var arg1 = req.params.arg1;
	td.callBackend([ command, tdisk, arg1 ], function(result){
		res.json(result);
	});
});

app.get("/request/tdisk/:tdisk/:command/:arg1/:arg2", function(req, res, next){
	var tdisk = req.params.tdisk;
	var command = req.params.command;
	var arg1 = req.params.arg1;
	var arg2 = req.params.arg2;
	td.callBackend([ command, tdisk, arg1, arg2 ], function(result){
		res.json(result);
	});
});

app.get("/request/tdisk/:tdisk/:command/:arg1/:arg2/:arg3", function(req, res, next){
	var tdisk = req.params.tdisk;
	var command = req.params.command;
	var arg1 = req.params.arg1;
	var arg2 = req.params.arg2;
	var arg2 = req.params.arg3;
	td.callBackend([ command, tdisk, arg1, arg2, arg3 ], function(result){
		res.json(result);
	});
});

app.listen(8080);
