function sendRequest(type, parameters, callback){
	var host = window.location.hostname;
	
	var url = "config://"+host+"/request?type="+type;
	if(parameters != null){
		for(var param in parameters){
			url += "&" + encodeURIComponent(param) + "=" + encodeURIComponent(parameters[param]);
		}
	}
	
	var xmlHttp = new XMLHttpRequest();
	xmlHttp.open("GET", url, true);
	xmlHttp.onreadystatechange = function() { 
		if (xmlHttp.readyState == 4 && xmlHttp.status == 200){
			try {
				if(callback != null)callback(null, JSON.parse(xmlHttp.responseText));
			} catch (e) {
				if(callback != null)callback("Error parsing json response: " + e + " ("+xmlHttp.responseText+")", null);
			}
		}
	}
	xmlHttp.send();
}

function handleError(error){
	if(error == null)return false;
	
	var errorElement = document.getElementById("error");
	error.innerHTML = error;
	return true;
}

function findTDisks(elementName, connection, loadingElementName){
	if(connection == null)connection = "all";

	var element = document.getElementById(elementName);
	element.innerHTML = "";

	var loadingElementName;
	if(loadingElementName != null)loadingElement = document.getElementById(loadingElementName);

	var oldClass;
	if(loadingElement != null){
		oldClass = loadingElement.className;
		loadingElement.className += " loading";
	}
	
	sendRequest("find_tdisks", { "connection": connection }, function(error, tdisks){
		if(handleError(error))return;
		
		tdisks.forEach(function(tdisk){
			var a = document.createElement("a");
			a.href = "javascript:void(0)";
			a.onclick = function() { tDiskSelected(tdisk) };
			element.appendChild(a);

			var td = document.createElement("div");
			td.innerHTML = tdisk.name;
			a.appendChild(td);
		});

		if(loadingElement != null){
			loadingElement.className = oldClass;
		}
	});
}

function tDiskSelected(tdisk){
	sendRequest("tdisk_selected", tdisk);
}
