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

app.get('/request/:name', function (req, res) {
    var name = req.params.name;
    console.log('Requested ' + name);
    res.send({
		response: "Antwort: " + name,
		logmessage: "Blabla"
	});
});

app.listen(8080);
