const electron = require("electron");
const app = electron.app;
const BrowserWindow = electron.BrowserWindow;
const protocol = electron.protocol;
const http = require("http");
const url = require("url");
const contentType = require("content-type");
const evilscan = require("evilscan");
const fs = require("fs");
const mime = require("mime-types");
const querystring = require("querystring");
const ip = require("ip");
const serialport = require("./serialport");

const tDiskFakeName = "tdisk-host-fake-name";

let configWindow;
let mainWindow;

app.on('ready', function()
{
	createConfigWindow(function(configuration){
		console.log("Starting main window");
		setupTDiskProtocol(configuration);
		createTDiskWindow();
	});
});

app.on('window-all-closed', function () {
	app.quit();
});

var HttpHandler = function(hostname, port){
	this.hostname = hostname;
	this.port = port;
}

HttpHandler.prototype.send = function(request, callback){
	request.hostname = this.hostname;
	request.port = this.port;
	
	var r = http.request(request, function(response){
		var str = '';

		response.on('data', function (chunk) {
			str += chunk;
		});

		response.on('end', function () {
			var content = contentType.parse(r.res.headers["content-type"]);
			callback(null, { mimeType: content.type, data: str });
		});
	});
	
	r.on('error', function(error){
		callback("Problem with request: " + error.message, null);
	});
	
	r.end();
}

var SerialHandler = function(port){
	this.port = port;
	this.fd = new serialport.SerialPort(this.port);
}

SerialHandler.prototype.send = function(request, callback){
	this.fd.request(request, function(error, response){
		callback(error, { mimeType: "text/html", data: response });
	});
}

function setupTDiskProtocol(configuration){
	var handler;
	
	if(configuration.communication == "Network"){
		handler = new HttpHandler(configuration.ip, configuration.port);
	}else if(configuration.communication == "USB"){
		handler = new SerialHandler(configuration.port);
	}

	protocol.interceptStringProtocol('http', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.hostname == tDiskFakeName){
			handler.send(parsed, function(error, response){
				if(error != null)console.log("Error passing through HTTP request: " + error);
				callback(response);
			});
		}else{
			var request = http.request(parsed, function(response){
				var str = '';

				response.on('data', function (chunk) {
					str += chunk;
				});

				response.on('end', function () {
					var content = contentType.parse(request.res.headers["content-type"]);
					callback({ mimeType: content.type, data: str });
				});
			});
			
			request.on('error', function(error){
				console.log("Problem with request: " + error.message);
			});
			
			request.end();
		}
	});
}

function createTDiskWindow(){
	mainWindow = new BrowserWindow({width: 800, height: 600});
	mainWindow.setMenuBarVisibility(false);
	mainWindow.loadURL("http://"+tDiskFakeName);
	mainWindow.on('closed', function () {
		mainWindow = null;
	});
}

function createConfigWindow(finishedCallback){
	protocol.registerStringProtocol('config', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.path.startsWith("/request")){
			var query;
			if(parsed.query instanceof Object)query = parsed.query;
			else query = querystring.parse(parsed.query);
			console.log(query);
			switch(query["type"]){
			case "find_tdisks":
				findTDisks(function(tdisks){
					callback({ data: JSON.stringify(tdisks) });
				});
				break;
			case "tdisk_selected":
				finishedCallback({
					communication: query.communication,
					hostname: query.name,
					ip: query.ip,
					port: query.port
				});
				callback({ data: "" });
				configWindow.close();
				break;
			default:
				callback({ data: "Unknown query " + query["type"] });
				break;
			}
		}else{
			file = __dirname + '/resources/config' + parsed.path;
			fs.readFile(file, "utf8", function(error, data){
				if(error != null)console.log(error);
				callback({ mimeType: mime.lookup(file), data: data });
			});
		}
	});

	configWindow = new BrowserWindow({width: 800, height: 600});
	configWindow.setMenuBarVisibility(false);
	configWindow.loadURL("config://cfg/index.html");
	configWindow.on('closed', function () {
		configWindow = null;
	});
}

function findTDisks(callback){
	var tdisks = [];
	var baseAddress = ip.mask(ip.address(), '255.255.255.0');
	
	var options = {
		target: baseAddress+"/24",
		port: "80,8080",
		status: "O"
	};
	 
	var scanner = new evilscan(options);
	 
	scanner.on('result',function(data) {
		/*var request = http.request({
			host: data.ip,
			port: data.port,
			path: "/request/control/get_tdisk_name"
		}, function(response){
			var name = '';

			response.on('data', function (chunk) {
				name += chunk;
			});

			response.on('end', function () {
				if(response.statusCode == 200){
					tdisks.push({
						communication: "Network",
						port: data.port,
						ip: data.ip,
						name: JSON.parse(name)
					});
				}
			});
		}).end();*/
		
		var client = new HttpHandler(data.ip, data.port);
		client.send(http.request({
			host: data.ip,
			port: data.port,
			path: "/request/control/get_tdisk_name"
		}), function(error, response){
			if(error != null)return;

			var name = null;
			try {
				name = JSON.parse(response.data);
			} catch(e) {
				return;
			}

			tdisks.push({
				communication: "Network",
				port: data.port,
				ip: data.ip,
				name: name
			});
		});
	});

	var missing = 1;
	var decrementMissing = function(){
		missing--;
		if(missing == 0)
			callback(tdisks);
	}
	 
	scanner.on('error',function(error) {
		console.log(error);
	});
	 
	scanner.on('done',function() {
		decrementMissing();
	});

	scanner.run();

	serialport.list(function(error, ports){
		if(error != null)console.log("Error listing serial ports: "+error);
		missing += ports.length;
		console.log(ports.length + " serial ports");
		ports.forEach(function(p){
			var port = new SerialHandler(p.comName);
			port.send("/request/control/get_tdisk_name", function(error, response) {
				if(error != null){
					console.log("Error writing to " + p.comName + ": " + error);
					return;
				}

				var name = null;
				try {
					name = JSON.parse(response.data);
				} catch (error) {
					return;
				}

				tdisks.push({
					communication: "USB",
					port: p.name,
					ip: p.name,
					name: name
				});

				decrementMissing();
			}, 5000);
		});
	});
}
